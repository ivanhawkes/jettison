#pragma once

#include <entt/entt.hpp>

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include <jettison/reflect/Reflect.h>

// What the two archives share: how a type is written, decided once from its meta type, and the
// path that names a value in an error.
namespace Jettison::Serialise::Detail
{
class Path;

enum class Kind : std::uint8_t
{
	Bool,
	Signed,
	Unsigned,
	Float,
	String,
	Enum,
	Class,
	Sequence,
	// A std::map or std::unordered_map keyed by a std::string or a registered enumeration: a mapping
	// in YAML, its entries in the order of their keys' text in both archives.
	Map,
	// A std::optional field: written only when it holds a value, and read as holding one when the
	// data names it.
	Optional,
	// A YamlTree: any YAML, kept as it was given. The binary archive has none.
	Tree,
};

// Bool, Signed, Unsigned and Float are leaves of one or more components of one width, stored
// contiguously: a scalar is one component, a GLM vector several. View and Make move a leaf
// between a meta_any and those component bytes; a String is viewed and made as std::string.
struct Shape
{
	Kind kind{Kind::Class};
	std::uint8_t width{0};
	std::uint8_t count{1};
	const void *(*view)(const entt::meta_any &){nullptr};
	entt::meta_any (*make)(const void *){nullptr};
	const Reflect::OptionalTraits *optional{nullptr};
};

// A map's entry: its key's text (the string, or the enumerator's name), its key and its value.
struct MapEntry
{
	std::string text;
	entt::meta_any key;
	entt::meta_any value;
};

// The entries of a Map value in the order of their keys' text, the order both archives write: an
// unordered map's own order would write the same contents differently. Throws UnsupportedTypeError
// for a set, which has no values, or a key that is neither a string nor a registered enumeration.
std::vector<MapEntry> MapEntries(const entt::meta_any &map, const Path &path);

// The same check, for a map about to be read into.
void CheckMap(const entt::meta_associative_container &entries, const Path &path);

// The key a text names in a map of the entries' key type, or an empty any for a name that is no
// enumerator.
entt::meta_any MapKey(const entt::meta_associative_container &entries, const std::string &text);

// A key's text: the string, or the enumerator's name, empty for a value that is no enumerator.
std::string KeyText(const entt::meta_any &key);

// A registered enumeration's names, "steady, blinking", for a description and for what a refusal
// allows.
std::string EnumeratorsOf(const entt::meta_type &type);

// Whether a field's value is an optional holding nothing, which an archive leaves out.
bool IsEmptyOptional(const entt::meta_any &value);

// The shape of a type, or UnsupportedTypeError naming the path. The type of a Class shape is
// registered with Reflect.
Shape ShapeOf(const entt::meta_type &type, const Path &path);

// A leaf's component as YAML has it: true, 0.5, .inf.
std::string ComponentText(const Shape &shape, const std::byte *bytes);

// The widest leaf: four components of eight bytes, a glm::dvec4.
inline constexpr std::size_t kMaxLeafBytes = 32;

// A value's path for an error message, "Cargo.holds[2].mass", built as the archive descends.
class Path
{
  public:
	explicit Path(std::string_view root) : m_root{root}
	{
	}

	// Built when an error wants it, not as the archive descends.
	std::string Text() const;

	// Appends ".name" or "[index]" for the life of the returned scope. The name outlives the scope.
	class Scope
	{
	  public:
		explicit Scope(Path &path) : m_path{path}
		{
		}

		~Scope()
		{
			m_path.m_segments.pop_back();
		}

		Scope(const Scope &) = delete;

		Scope &operator=(const Scope &) = delete;

	  private:
		Path &m_path;
	};

	[[nodiscard]] Scope Field(std::string_view name)
	{
		m_segments.push_back({name, 0, false});
		return Scope{*this};
	}

	[[nodiscard]] Scope Element(std::size_t index)
	{
		m_segments.push_back({{}, index, true});
		return Scope{*this};
	}

  private:
	struct Segment
	{
		std::string_view name;
		std::size_t index;
		bool element;
	};

	std::string m_root;
	std::vector<Segment> m_segments;
};

// A default-constructed value of an archive's root type, or UnsupportedTypeError naming the archive
// ("YamlArchive") and the root.
entt::meta_any Construct(const entt::meta_type &type, std::string_view archive, std::string_view root);

// Throws std::logic_error unless a chain of migrations (its format) is the root's own.
void CheckChain(std::string_view format, std::string_view root, std::string_view archive);

// A value as YAML has it, on one line and whatever its limits: a description's defaults.
std::string OnOneLine(const entt::meta_any &value);

// Throws UnsupportedTypeError unless type is a class registered with Reflect, which is what an
// archive's root must be. The name is what errors and the binary header use.
std::string_view RootName(const entt::meta_type &type);
} // namespace Jettison::Serialise::Detail
