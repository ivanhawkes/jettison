#include "Shape.h"

#include <jettison/core/Bytes.h>
#include <jettison/core/Text.h>
#include <jettison/reflect/Reflect.h>
#include <jettison/serialise/Archive.h>
#include <jettison/serialise/Migration.h>
#include <jettison/vfs/FileSystem.h>

#include <yaml-cpp/yaml.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstring>
#include <format>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace Jettison::Serialise
{
namespace
{
using Detail::Kind;
using Detail::Path;
using Detail::Shape;
using Reflect::Attribute;

constexpr std::string_view kVersionKey = "version";

// A patch's tags for a sequence that adds to the one below it (YamlArchive::ReadLayered).
constexpr std::string_view kAppendTag = "!append";
constexpr std::string_view kMergeTag = "!merge=";

// ... and for one that takes elements out of it: scalars equal to the listed ones, or elements
// whose named field equals one of them.
constexpr std::string_view kRemoveTag = "!remove";
constexpr std::string_view kRemoveByTag = "!remove=";

// The faults a check says of one document before it gives it up: past these it is no document of its
// type.
constexpr std::size_t kMostFaults = 100;

// The tag yaml-cpp gives a scalar written in quotes.
constexpr std::string_view kQuotedTag = "!";

// The most values a document says, and the most entries its patches merge. Under anchors and aliases a
// file of a megabyte could otherwise say as many as would fill the memory.
constexpr std::size_t kMaxValues = 4'000'000;

// Numbers are formatted and parsed by Core::FormatShortest and Core::ParseNumber rather than by
// yaml-cpp, whose stream conversions write a fixed precision and accept what a stream accepts.


template <typename T> std::string FormatFloat(T value)
{
	// YAML's spellings, which from_chars would not produce or accept.
	if (std::isnan(value))
		return ".nan";
	if (std::isinf(value))
		return value < 0 ? "-.inf" : ".inf";
	return Core::FormatShortest(value);
}


// YAML takes a leading '+', which from_chars does not.
template <typename T> bool ParseNumber(std::string_view text, T &value)
{
	if (text.starts_with('+'))
		text.remove_prefix(1);
	const std::optional<T> parsed = Core::ParseNumber<T>(text);
	if (parsed)
		value = *parsed;
	return parsed.has_value();
}


template <typename T> bool ParseFloat(std::string_view text, T &value)
{
	if (text == ".nan" || text == ".NaN" || text == ".NAN")
	{
		value = std::numeric_limits<T>::quiet_NaN();
		return true;
	}
	const bool negative = text.starts_with('-');
	if (negative || text.starts_with('+'))
		text.remove_prefix(1);
	if (text == ".inf" || text == ".Inf" || text == ".INF")
	{
		value = negative ? -std::numeric_limits<T>::infinity() : std::numeric_limits<T>::infinity();
		return true;
	}

	// from_chars also reads "inf" and "nan", which YAML calls strings.
	const bool startsANumber =
	    !text.empty() &&
	    (std::isdigit(static_cast<unsigned char>(text.front())) != 0 || text.front() == '.');
	if (!startsANumber)
		return false;
	const std::optional<T> parsed = Core::ParseNumber<T>(text);
	if (!parsed)
		return false;
	value = negative ? -*parsed : *parsed;
	return true;
}


// Whether a string written bare would read as something else to a YAML reader that is not
// type-directed, as this one is: a number, a bool (1.2's spellings and 1.1's, which yaml-cpp's
// own conversion still accepts) or one of YAML's non-finite floats. yaml-cpp quotes the null
// spellings itself.
bool LooksLikeAnotherType(std::string_view text)
{
	static constexpr std::array<std::string_view, 24> kWords{
	    "true", "True", "TRUE", "false", "False", "FALSE", "yes", "Yes", "YES", "no", "No", "NO",
	    "on",   "On",   "ON",   "off",   "Off",   "OFF",   "y",   "Y",   "n",   "N",  "~",  "null"};
	if (std::ranges::find(kWords, text) != kWords.end())
		return true;
	double number = 0.0;
	std::int64_t whole = 0;
	std::uint64_t positive = 0;
	return ParseFloat(text, number) || ParseNumber(text, whole) || ParseNumber(text, positive);
}


// What is wrong with a leaf's number that its field's limits do not allow, or nothing: judged as the
// field holds it, so the text of a float that is a limit is within it.
std::string LimitProblem(const entt::meta_data &field, const Shape &shape, std::string_view text)
{
	const Reflect::Limits *pLimits = field ? Reflect::LimitsOf(field) : nullptr;
	double number = 0.0;
	if (pLimits == nullptr || shape.kind == Kind::Bool || !ParseFloat(text, number))
		return {};
	if (shape.kind == Kind::Float && shape.width == sizeof(float))
		number = static_cast<float>(number);
	return pLimits->Allow(number) ? std::string{}
	                              : std::format("{} is out of its limits: {}", text, pLimits->Text());
}

class Writer
{
  public:
	explicit Writer(std::string_view root) : m_path{root}
	{
	}


	// For a description: one value on one line, whatever its field's limits.
	std::string OnOneLine(const entt::meta_any &value)
	{
		m_oneLine = true;
		m_emitter.SetMapFormat(YAML::Flow);
		Value(value);
		return m_emitter.c_str();
	}


	std::string Finish()
	{
		if (!m_emitter.good())
			throw UnsupportedTypeError{
			    std::format("YamlArchive: {}: {}", m_path.Text(), m_emitter.GetLastError())};
		return std::string{m_emitter.c_str()} + '\n';
	}


	void Root(const entt::meta_any &value, FormatVersion version)
	{
		m_emitter << YAML::BeginMap;
		m_emitter << YAML::Key << std::string{kVersionKey} << YAML::Value << version.version;
		Fields(value, true);
		m_emitter << YAML::EndMap;
	}

  private:
	void Fields(const entt::meta_any &value, bool root)
	{
		for (const auto &[id, field] : value.type().data())
		{
			if (!Reflect::HasAll(Reflect::AttributesOf(field), Attribute::Saved))
				continue;
			const auto scope = m_path.Field(field.name());
			if (root && field.name() == kVersionKey)
				throw UnsupportedTypeError{std::format(
				    "YamlArchive: {}: a root type cannot save a field named 'version', which the "
				    "archive's own version uses",
				    m_path.Text())};
			const entt::meta_any member = field.get(value);
			if (Detail::IsEmptyOptional(member))
				continue;
			m_emitter << YAML::Key << std::string{field.name()} << YAML::Value;
			m_field = field;
			Value(member);
		}
	}


	void Value(const entt::meta_any &value)
	{
		const Shape shape = Detail::ShapeOf(value.type(), m_path);
		switch (shape.kind)
		{
			case Kind::Bool:
			case Kind::Signed:
			case Kind::Unsigned:
			case Kind::Float: Leaf(shape, shape.view(value)); return;
			case Kind::String:
			{
				const auto &text = *static_cast<const std::string *>(shape.view(value));
				if (LooksLikeAnotherType(text))
					m_emitter << YAML::DoubleQuoted;
				m_emitter << text;
				return;
			}
			case Kind::Enum:
			{
				const std::string_view name = Reflect::EnumName(value);
				if (name.empty())
					throw UnsupportedTypeError{std::format(
					    "YamlArchive: {}: the value is not an enumerator registered for '{}'",
					    m_path.Text(), value.type().name())};
				m_emitter << std::string{name};
				return;
			}
			case Kind::Class:
				m_emitter << YAML::BeginMap;
				Fields(value, false);
				m_emitter << YAML::EndMap;
				return;
			case Kind::Sequence: Sequence(value); return;
			case Kind::Map: Map(value); return;
			case Kind::Optional:
				// Fields leave an empty one out; anywhere else there is no key to leave out.
				if (!shape.optional->hasValue(value))
					throw UnsupportedTypeError{std::format(
					    "YamlArchive: {}: an empty optional can only be a field, which is left out",
					    m_path.Text())};
				Value(shape.optional->value(value));
				return;
			case Kind::Tree:
			{
				const auto *pTree = value.try_cast<const YamlTree>();
				Tree(pTree != nullptr && pTree->pNode ? *pTree->pNode : YAML::Node{});
				return;
			}
		}
	}


	// As it was read: its tags, its order, its quotes, and what was written on one line.
	void Tree(const YAML::Node &node)
	{
		const std::string &tag = node.Tag();
		if (tag.starts_with('!') && tag != kQuotedTag)
			m_emitter << YAML::LocalTag(tag.substr(1));
		if (node.IsMap() || node.IsSequence())
			m_emitter << (node.Style() == YAML::EmitterStyle::Flow ? YAML::Flow : YAML::Block);
		if (node.IsMap())
		{
			m_emitter << YAML::BeginMap;
			for (const auto &entry : node)
			{
				m_emitter << YAML::Key;
				Tree(entry.first);
				m_emitter << YAML::Value;
				Tree(entry.second);
			}
			m_emitter << YAML::EndMap;
		}
		else if (node.IsSequence())
		{
			m_emitter << YAML::BeginSeq;
			for (const YAML::Node &element : node)
				Tree(element);
			m_emitter << YAML::EndSeq;
		}
		else if (node.IsScalar())
		{
			if (tag == kQuotedTag)
				m_emitter << YAML::DoubleQuoted;
			m_emitter << node.Scalar();
		}
		else
			m_emitter << YAML::Null;
	}


	void Leaf(const Shape &shape, const void *components)
	{
		if (shape.count > 1)
			m_emitter << YAML::Flow << YAML::BeginSeq;
		const auto *bytes = static_cast<const std::byte *>(components);
		for (std::uint8_t index = 0; index < shape.count; ++index)
		{
			const std::string text = Component(shape, bytes + std::size_t{index} * shape.width);
			if (const std::string problem = LimitProblem(m_field, shape, text);
			    !m_oneLine && !problem.empty())
				throw FormatError{std::format("YamlArchive: {}: {}", m_path.Text(), problem)};
			m_emitter << text;
		}
		if (shape.count > 1)
			m_emitter << YAML::EndSeq;
	}


	static std::string Component(const Shape &shape, const std::byte *bytes)
	{
		const auto load = [bytes]<typename T>(T value)
		{
			std::memcpy(&value, bytes, sizeof(T));
			return value;
		};
		switch (shape.kind)
		{
			case Kind::Bool: return load(bool{}) ? "true" : "false";
			case Kind::Float:
				return shape.width == 4 ? FormatFloat(load(float{})) : FormatFloat(load(double{}));
			case Kind::Signed:
				switch (shape.width)
				{
					case 1: return Core::FormatShortest(load(std::int8_t{}));
					case 2: return Core::FormatShortest(load(std::int16_t{}));
					case 4: return Core::FormatShortest(load(std::int32_t{}));
					default: return Core::FormatShortest(load(std::int64_t{}));
				}
			default:
				switch (shape.width)
				{
					case 1: return Core::FormatShortest(load(std::uint8_t{}));
					case 2: return Core::FormatShortest(load(std::uint16_t{}));
					case 4: return Core::FormatShortest(load(std::uint32_t{}));
					default: return Core::FormatShortest(load(std::uint64_t{}));
				}
		}
	}


	void Sequence(const entt::meta_any &value)
	{
		// begin() is not const on a container, even one over a const value.
		entt::meta_sequence_container elements = value.as_sequence_container();

		// Elements that are maps or sequences of their own go one to a line; a list of numbers,
		// names or vectors goes on one, as the scene format writes a vector.
		const Kind kind = Detail::ShapeOf(elements.value_type(), m_path).kind;
		const bool nested =
		    kind == Kind::Class || kind == Kind::Sequence || kind == Kind::Map || kind == Kind::Tree;
		m_emitter << (nested && !m_oneLine ? YAML::Block : YAML::Flow) << YAML::BeginSeq;
		std::size_t index = 0;
		for (const entt::meta_any element : elements)
		{
			const auto scope = m_path.Element(index++);
			Value(element);
		}
		m_emitter << YAML::EndSeq;
	}


	void Map(const entt::meta_any &value)
	{
		m_emitter << YAML::BeginMap;
		for (const Detail::MapEntry &entry : Detail::MapEntries(value, m_path))
		{
			const auto scope = m_path.Field(entry.text);
			m_emitter << YAML::Key;
			if (LooksLikeAnotherType(entry.text))
				m_emitter << YAML::DoubleQuoted;
			m_emitter << entry.text << YAML::Value;
			Value(entry.value);
		}
		m_emitter << YAML::EndMap;
	}

	YAML::Emitter m_emitter;
	Path m_path;

	// The field being written.
	entt::meta_data m_field;
	bool m_oneLine{false};
};

class Reader
{
  public:
	// Given a check, a fault is told to it, in place of being thrown, where the rest can be read on.
	explicit Reader(std::string_view root, const Check *pCheck = nullptr)
	    : m_path{root}, m_pCheck{pCheck}
	{
	}


	void Root(
	    entt::meta_any &value, const YAML::Node &document, FormatVersion expected,
	    const YamlMigrations *migrations)
	{
		Fields(value, Current(document, expected, migrations), true);
	}


	// The document at the expected version: as it is, migrated by the chain, or refused.
	YAML::Node Current(
	    const YAML::Node &document, FormatVersion expected, const YamlMigrations *migrations)
	{
		if (!document.IsMap())
			Fail(document, "the document is not a mapping");
		const YAML::Node version = document[std::string{kVersionKey}];
		if (!version)
			Fail(document, "the document has no version");
		std::uint32_t found = 0;
		if (!version.IsScalar() || !ParseNumber(version.Scalar(), found))
			Fail(version, std::format("the version '{}' is not a whole number", Text(version)));
		if (found == expected.version)
			return document;
		if (!migrations)
			throw FormatVersionError{m_path.Text(), found, expected.version};

		// The tree is the archive's own, parsed for this read, so the steps edit it in place: a copy
		// (YAML::Clone) would lose the lines every node was read from.
		YAML::Node migrated = document;
		migrations->Run(migrated, found);
		if (!migrated.IsMap())
			Fail(document, std::format("the migration from version {} left no mapping", found));
		migrated[std::string{kVersionKey}] = expected.version;
		return migrated;
	}


	// A patch, a mapping at the document's version, merged over the mapping below it as
	// YamlArchive::ReadLayered describes, as a new mapping. Nothing below is changed: yaml-cpp gives an
	// anchor and its aliases one node, so an edit made in place would reach every key that shares it.
	// The patch's nodes and the untouched ones below are reused, not copied, so an error read from the
	// merged tree names their own lines.
	YAML::Node Patch(const YAML::Node &below, const YAML::Node &patch, bool root)
	{
		// yaml-cpp finds a node key by identity, never by its text, so each key goes in once, as the
		// node it was read as, and a node is only ever constructed: assigning one aliases it.
		YAML::Node merged{YAML::NodeType::Map};

		// patch[key] below finds the first of a key given twice, and the second would go unsaid.
		std::vector<std::string_view> given;
		for (const auto &entry : patch)
		{
			CountValue(entry.first);
			const std::string &key = entry.first.Scalar();
			if (std::ranges::find(given, key) != given.end())
				Fail(entry.first, std::format("the key '{}' is given twice", key));
			given.push_back(key);
		}
		for (const auto &entry : below)
		{
			const std::string &key = entry.first.Scalar();
			const YAML::Node value = patch[key];
			if (!value || (root && key == kVersionKey))
				merged[entry.first] = entry.second;
			else if (const std::optional<YAML::Node> patched = Patched(&entry.second, value, key))
				merged[entry.first] = *patched;
		}
		for (const auto &entry : patch)
		{
			const std::string &key = entry.first.Scalar();
			if ((root && key == kVersionKey) || below[key])
				continue;
			if (const std::optional<YAML::Node> patched = Patched(nullptr, entry.second, key))
				merged[entry.first] = *patched;
		}
		return merged;
	}


	// What a patch's value makes of the one below it under the same key, which may be absent (null):
	// nullopt takes the key out. A mapping is merged over an empty one where there is none below, so a
	// mod's first record follows the same rules as its edits.
	std::optional<YAML::Node> Patched(
	    const YAML::Node *pExisting, const YAML::Node &value, const std::string &key)
	{
		const Path::Scope scope = m_path.Field(key);
		const std::string &tag = value.Tag();
		const bool sequenceBelow = pExisting != nullptr && pExisting->IsSequence();
		const auto refusal = [&]
		{
			return std::format(
			    "a sequence tagged {} is over {} below it", tag,
			    Describe(pExisting != nullptr ? *pExisting : YAML::Node{}));
		};

		if (tag == kRemoveTag || tag.starts_with(kRemoveByTag))
		{
			if (!value.IsSequence())
				Fail(value, std::format("a value tagged {} is a sequence", tag));
			if (!sequenceBelow)
				Fail(value, refusal());
			return RemoveFrom(
			    *pExisting, value, tag == kRemoveTag ? "" : tag.substr(kRemoveByTag.size()));
		}
		if (tag == kAppendTag || tag.starts_with(kMergeTag))
		{
			if (!value.IsSequence())
				Fail(value, std::format("a value tagged {} is a sequence", tag));
			if (pExisting != nullptr && !sequenceBelow)
				Fail(value, refusal());
			const YAML::Node none{YAML::NodeType::Sequence};
			const YAML::Node &sequence = sequenceBelow ? *pExisting : none;
			if (tag != kAppendTag)
				return MergeBy(sequence, value, tag.substr(kMergeTag.size()));
			YAML::Node appended{YAML::NodeType::Sequence};
			for (const YAML::Node &element : sequence)
				appended.push_back(element);
			for (const YAML::Node &element : value)
				appended.push_back(element);
			return appended;
		}
		if (value.IsNull())
			return std::nullopt;
		if (value.IsMap())
			return Patch(
			    pExisting != nullptr && pExisting->IsMap() ? *pExisting
			                                               : YAML::Node{YAML::NodeType::Map},
			    value, false);
		return value;
	}


	// The sequence below without the elements a patch tagged !remove (or !remove=<field>) lists, as a
	// new node: yaml-cpp cannot take an element out of a sequence. Naming what the sequence below
	// does not hold is the modder's mistake, so it is refused rather than ignored.
	YAML::Node RemoveFrom(const YAML::Node &below, const YAML::Node &patch, std::string_view field)
	{
		const std::string name{field};
		const auto keyOf = [&name](const YAML::Node &element) -> const std::string *
		{
			if (name.empty())
				return element.IsScalar() ? &element.Scalar() : nullptr;
			if (!element.IsMap())
				return nullptr;
			const YAML::Node key = element[name];
			return key && key.IsScalar() ? &key.Scalar() : nullptr;
		};

		std::vector<bool> removed(below.size(), false);
		for (std::size_t index = 0; index < patch.size(); ++index)
		{
			const Path::Scope scope = m_path.Element(index);
			const YAML::Node listed = patch[index];
			if (!listed.IsScalar())
				Fail(listed, "an element to remove is a scalar");
			bool found = false;
			for (std::size_t candidate = 0; candidate < below.size(); ++candidate)
			{
				const std::string *key = keyOf(below[candidate]);
				if (key && *key == listed.Scalar())
				{
					removed[candidate] = true;
					found = true;
				}
			}
			if (!found)
				Fail(listed, std::format("'{}' is not in the sequence below it", listed.Scalar()));
		}

		YAML::Node kept{YAML::NodeType::Sequence};
		for (std::size_t index = 0; index < below.size(); ++index)
			if (!removed[index])
				kept.push_back(below[index]);
		return kept;
	}


	// A sequence tagged !merge=<field> merged into the sequence below it, element by element, matched
	// by the field, as a new sequence: an element matched is patched, one not is added at the end,
	// merged over an empty mapping as a first record under a key is.
	YAML::Node MergeBy(const YAML::Node &below, const YAML::Node &patch, std::string_view field)
	{
		if (field.empty())
			Fail(patch, "a sequence tagged !merge= names the field its elements are matched by");
		const std::string name{field};

		// Handles of this vector's own, changed by reset alone: assignment would change the node below.
		std::vector<YAML::Node> elements(below.begin(), below.end());
		for (std::size_t index = 0; index < patch.size(); ++index)
		{
			const Path::Scope scope = m_path.Element(index);
			const YAML::Node element = patch[index];
			const YAML::Node key = element.IsMap() ? element[name] : YAML::Node{};
			if (!key || !key.IsScalar())
				Fail(element, std::format("an element merged by its '{}' has no '{}'", name, name));
			const auto match = std::ranges::find_if(
			    elements,
			    [&name, &key](const YAML::Node &candidate)
			    {
				    return candidate.IsMap() && candidate[name] && candidate[name].IsScalar() &&
				           candidate[name].Scalar() == key.Scalar();
			    });
			if (match == elements.end())
				elements.push_back(Patch(YAML::Node{YAML::NodeType::Map}, element, false));
			else
				match->reset(Patch(*match, element, false));
		}

		YAML::Node merged{YAML::NodeType::Sequence};
		for (const YAML::Node &element : elements)
			merged.push_back(element);
		return merged;
	}

  private:
	void CountValue(const YAML::Node &node)
	{
		if (++m_values > kMaxValues)
			Fail(node, std::format("the document says more than {} values", kMaxValues));
	}


	// Reads one field or element: in a check, what is wrong with it is told and leaves it as it was.
	template <typename Read> void Part(Read read)
	{
		if (m_pCheck == nullptr)
		{
			read();
			return;
		}
		try
		{
			read();
		}
		catch (const FormatError &fault)
		{
			if (++m_faults >= kMostFaults)
				throw;
			m_pCheck->fault(fault);
		}
	}


	FormatError Fault(const YAML::Node &node, std::string_view problem) const
	{
		const YAML::Mark mark = node.Mark();
		if (mark.is_null())
			return FormatError{std::format("YamlArchive: {}: {}", m_path.Text(), problem)};
		return FormatError{
		    std::format("YamlArchive: {}: {} (line {})", m_path.Text(), problem, mark.line + 1)};
	}


	[[noreturn]] void Fail(const YAML::Node &node, std::string_view problem) const
	{
		if (m_pCheck != nullptr && m_pCheck->unread)
			m_pCheck->unread(m_path.Text());
		throw Fault(node, problem);
	}


	// What is wrong with a value that is of its type: a check tells it and keeps the value, so that a
	// rule that asks whether the field was given is not broken by it too.
	void Object(const YAML::Node &node, std::string_view problem)
	{
		if (m_pCheck == nullptr || ++m_faults >= kMostFaults)
			Fail(node, problem);
		m_pCheck->fault(Fault(node, problem));
	}


	static std::string NotOneOf(std::string_view name, const entt::meta_type &type)
	{
		return std::format(
		    "'{}' is not a '{}', which is one of {}", name, type.name(), Detail::EnumeratorsOf(type));
	}


	static std::string Text(const YAML::Node &node)
	{
		if (node.IsScalar())
			return node.Scalar();
		if (node.IsMap())
			return "a mapping";
		if (node.IsSequence())
			return "a sequence";
		return "nothing";
	}


	// The field a class may be given as alone (Attribute::Alone); none for any other type.
	static entt::meta_data AloneField(const entt::meta_type &type)
	{
		for (const auto &[id, field] : type.data())
			if (Reflect::HasAll(Reflect::AttributesOf(field), Attribute::Saved | Attribute::Alone))
				return field;
		return {};
	}


	// Whether the node is one element of a sequence of that type, rather than a sequence of them: the
	// value of a field given alone, a number or a vector, or the element's own mapping.
	bool IsOneElement(const entt::meta_type &type, const YAML::Node &node)
	{
		const entt::meta_data alone = AloneField(type);
		if (!alone)
			return false;
		return !node.IsSequence() || (Detail::ShapeOf(alone.type(), m_path).count > 1 &&
		                              node.size() > 0 && node[0].IsScalar());
	}


	void Fields(entt::meta_any &value, const YAML::Node &node, bool root)
	{
		if (const entt::meta_data alone = AloneField(value.type()); alone && !root && !node.IsMap())
		{
			entt::meta_any member = alone.get(value);
			m_field = alone;
			Value(member, node);
			if (!alone.set(value, std::move(member)))
				throw UnsupportedTypeError{
				    std::format("YamlArchive: {}: the field could not be set", m_path.Text())};
			return;
		}
		if (!node.IsMap())
			Fail(
			    node, std::format(
			              "expected a mapping of '{}' fields, found {}", value.type().name(),
			              node.IsScalar() ? "'" + node.Scalar() + "'" : Text(node)));
		std::vector<std::string_view> seen;
		for (const auto &entry : node)
			Part([&] { Field(value, entry.first, entry.second, root, seen); });
	}


	void Field(
	    entt::meta_any &value, const YAML::Node &key, const YAML::Node &node, bool root,
	    std::vector<std::string_view> &seen)
	{
		if (!key.IsScalar())
			Fail(key, "a field name is not a scalar");
		const std::string &name = key.Scalar();
		if (root && name == kVersionKey)
			return;
		const entt::meta_data field = Reflect::FindField(value.type(), name);
		const auto scope = m_path.Field(name);
		if (!field || !Reflect::HasAll(Reflect::AttributesOf(field), Attribute::Saved))
			Fail(key, std::format("'{}' has no saved field '{}'", value.type().name(), name));
		if (std::ranges::find(seen, field.name()) != seen.end())
			Fail(key, "the field is given twice");
		seen.push_back(field.name());

		// Read into the field's current value, so a nested class keeps the defaults its
		// owner gave it for anything the data leaves out.
		entt::meta_any member = field.get(value);
		m_field = field;
		Value(member, node);
		if (!field.set(value, std::move(member)))
			throw UnsupportedTypeError{
			    std::format("YamlArchive: {}: the field could not be set", m_path.Text())};
	}


	void Value(entt::meta_any &value, const YAML::Node &node)
	{
		CountValue(node);
		const Shape shape = Detail::ShapeOf(value.type(), m_path);
		switch (shape.kind)
		{
			case Kind::Bool:
			case Kind::Signed:
			case Kind::Unsigned:
			case Kind::Float: value = Leaf(shape, node); return;
			case Kind::String:
			{
				if (!node.IsScalar())
					Fail(node, std::format("expected a string, found {}", Text(node)));
				value = shape.make(&node.Scalar());
				if (m_pCheck != nullptr && m_pCheck->exists && !node.Scalar().empty() && m_field &&
				    Reflect::HasAll(Reflect::AttributesOf(m_field), Attribute::File) &&
				    !m_pCheck->exists(node.Scalar()))
					Object(node, std::format("there is no file '{}'", node.Scalar()));
				return;
			}
			case Kind::Enum:
			{
				if (!node.IsScalar())
					Fail(
					    node,
					    std::format("expected a '{}' name, found {}", value.type().name(), Text(node)));
				entt::meta_any enumerator = Reflect::EnumValue(value.type(), node.Scalar());
				if (!enumerator)
					Fail(node, NotOneOf(node.Scalar(), value.type()));
				value = std::move(enumerator);
				return;
			}
			case Kind::Class: Fields(value, node, false); return;
			case Kind::Sequence: Sequence(value, node); return;
			case Kind::Map: Map(value, node); return;
			case Kind::Optional:
			{
				// Into the value it holds already, if any, as a nested class keeps its defaults.
				entt::meta_any held = shape.optional->hasValue(value)
				                          ? shape.optional->value(value)
				                          : shape.optional->valueType().construct();
				Value(held, node);
				value = shape.optional->make(held);
				return;
			}
			case Kind::Tree: value = YamlTree{std::make_shared<const YAML::Node>(node)}; return;
		}
	}


	entt::meta_any Leaf(const Shape &shape, const YAML::Node &node)
	{
		alignas(8) std::array<std::byte, Detail::kMaxLeafBytes> components{};
		if (shape.count == 1)
			LimitedComponent(shape, node, components.data());
		else
		{
			if (!node.IsSequence() || node.size() != shape.count)
				Fail(
				    node, std::format(
				              "expected a sequence of {} numbers, found {}", shape.count,
				              node.IsSequence() ? std::format("{}", node.size()) : Text(node)));
			for (std::size_t index = 0; index < shape.count; ++index)
				LimitedComponent(shape, node[index], components.data() + index * shape.width);
		}
		return shape.make(components.data());
	}


	void LimitedComponent(const Shape &shape, const YAML::Node &node, std::byte *bytes)
	{
		Component(shape, node, bytes);
		if (const std::string problem = LimitProblem(m_field, shape, node.Scalar()); !problem.empty())
			Object(node, problem);
	}


	void Component(const Shape &shape, const YAML::Node &node, std::byte *bytes)
	{
		const auto store = [bytes](auto value) { std::memcpy(bytes, &value, sizeof(value)); };
		const std::string text = node.IsScalar() ? node.Scalar() : std::string{};
		switch (shape.kind)
		{
			case Kind::Bool:
				// YAML 1.2's two spellings, not 1.1's yes, no, on and off.
				if (text != "true" && text != "false")
					Fail(node, std::format("expected true or false, found {}", Describe(node)));
				store(text == "true");
				return;
			case Kind::Float:
			{
				bool parsed = false;
				if (shape.width == 4)
				{
					float value = 0.0f;
					parsed = node.IsScalar() && ParseFloat(text, value);
					store(value);
				}
				else
				{
					double value = 0.0;
					parsed = node.IsScalar() && ParseFloat(text, value);
					store(value);
				}
				if (!parsed)
					Fail(node, std::format("expected a number, found {}", Describe(node)));
				return;
			}
			case Kind::Signed:
			case Kind::Unsigned:
				if (!node.IsScalar() || !Integer(shape, text, bytes))
					Fail(
					    node, std::format(
					              "expected a whole number that fits {} {}-bit, found {}",
					              shape.kind == Kind::Signed ? "a signed" : "an unsigned",
					              shape.width * 8, Describe(node)));
				return;
			default: return;
		}
	}


	static bool Integer(const Shape &shape, std::string_view text, std::byte *bytes)
	{
		// Parsed at the field's own width, so from_chars reports a value out of its range.
		const auto parse = [text, bytes]<typename T>(T value)
		{
			if (!ParseNumber(text, value))
				return false;
			std::memcpy(bytes, &value, sizeof(T));
			return true;
		};
		if (shape.kind == Kind::Signed)
		{
			switch (shape.width)
			{
				case 1: return parse(std::int8_t{});
				case 2: return parse(std::int16_t{});
				case 4: return parse(std::int32_t{});
				default: return parse(std::int64_t{});
			}
		}
		switch (shape.width)
		{
			case 1: return parse(std::uint8_t{});
			case 2: return parse(std::uint16_t{});
			case 4: return parse(std::uint32_t{});
			default: return parse(std::uint64_t{});
		}
	}


	static std::string Describe(const YAML::Node &node)
	{
		return node.IsScalar() ? "'" + node.Scalar() + "'" : Text(node);
	}


	void Sequence(entt::meta_any &value, const YAML::Node &node)
	{
		entt::meta_sequence_container elements = value.as_sequence_container();
		const entt::meta_type type = elements.value_type();
		if (IsOneElement(type, node))
		{
			entt::meta_any element = type.construct();
			Value(element, node);
			if (!elements.clear() || !elements.insert(elements.end(), std::move(element)))
				throw UnsupportedTypeError{
				    std::format("YamlArchive: {}: the element could not be inserted", m_path.Text())};
			return;
		}
		if (!node.IsSequence())
			Fail(node, std::format("expected a sequence, found {}", Describe(node)));

		// A container that cannot be cleared is fixed in size, a std::array: read in place, element
		// by element, from exactly as many.
		if (!elements.clear())
		{
			if (node.size() != elements.size())
				Fail(
				    node,
				    std::format(
				        "expected a sequence of {} elements, found {}", elements.size(), node.size()));
			std::size_t index = 0;
			for (entt::meta_any slot : elements)
			{
				const auto scope = m_path.Element(index);
				entt::meta_any element = type.construct();
				Value(element, node[index++]);
				if (!slot.assign(std::move(element)))
					throw UnsupportedTypeError{std::format(
					    "YamlArchive: {}: the element could not be assigned", m_path.Text())};
			}
			return;
		}
		for (std::size_t index = 0; index < node.size(); ++index)
		{
			const auto scope = m_path.Element(index);
			Part(
			    [&]
			    {
				    entt::meta_any element = type.construct();
				    Value(element, node[index]);
				    if (!elements.insert(elements.end(), std::move(element)))
					    throw UnsupportedTypeError{std::format(
					        "YamlArchive: {}: the element could not be inserted", m_path.Text())};
			    });
		}
	}


	void Map(entt::meta_any &value, const YAML::Node &node)
	{
		if (!node.IsMap())
			Fail(node, std::format("expected a mapping, found {}", Describe(node)));
		entt::meta_associative_container entries = value.as_associative_container();
		Detail::CheckMap(entries, m_path);
		entries.clear();
		for (const auto &entry : node)
			Part([&] { Entry(entries, entry.first, entry.second); });
	}


	void Entry(
	    entt::meta_associative_container &entries, const YAML::Node &named, const YAML::Node &node)
	{
		if (!named.IsScalar())
			Fail(named, "a key is not a scalar");
		const std::string &text = named.Scalar();
		const auto scope = m_path.Field(text);
		entt::meta_any key = Detail::MapKey(entries, text);
		if (!key)
			Fail(named, NotOneOf(text, entries.key_type()));
		entt::meta_any mapped = entries.mapped_type().construct();
		Value(mapped, node);
		if (!entries.insert(std::move(key), std::move(mapped)))
			Fail(named, "the key is given twice");
	}

	Path m_path;
	const Check *m_pCheck;
	std::size_t m_faults{0};

	// The field being read, whose limits every number in it is held to.
	entt::meta_data m_field;
	std::size_t m_values{0};
};
} // namespace


std::string Detail::OnOneLine(const entt::meta_any &value)
{
	return Writer{"a default"}.OnOneLine(value);
}


std::string YamlArchive::Write(const entt::meta_any &value, FormatVersion version)
{
	Writer writer{Detail::RootName(value.type())};
	writer.Root(value, version);
	return writer.Finish();
}

namespace
{
// The text as a YAML tree, or FormatError naming the root and the line.
YAML::Node Load(std::string_view text, std::string_view root)
{
	try
	{
		return YAML::Load(std::string{text});
	}
	catch (const YAML::Exception &error)
	{
		throw FormatError{
		    std::format("YamlArchive: {}: {} (line {})", root, error.msg, error.mark.line + 1)};
	}
}


entt::meta_any ReadDocument(
    std::string_view text, const entt::meta_type &type, FormatVersion expected,
    const YamlMigrations *migrations)
{
	const std::string_view root = Detail::RootName(type);
	YAML::Node document = Load(text, root);

	entt::meta_any value = Detail::Construct(type, "YamlArchive", root);
	Reader reader{root};
	reader.Root(value, document, expected, migrations);
	return value;
}


entt::meta_any ReadLayers(
    std::span<const YamlLayer> layers, const entt::meta_type &type, FormatVersion expected,
    const YamlMigrations *migrations, const Check *pCheck)
{
	const std::string_view root = Detail::RootName(type);
	if (layers.empty())
		throw std::invalid_argument{
		    std::format("YamlArchive: {}: a document in layers has at least one", root)};

	// Each layer is brought to the current version on its own, then merged into those below it.
	// Their errors name the layer; once merged, an error names every layer, and has the line of the
	// one whose value it is.
	// Each layer's result is a new node, so it is emplaced, not assigned: assigning a yaml-cpp node
	// would make the one below an alias of it.
	std::optional<YAML::Node> merged;
	for (std::size_t index = 0; index < layers.size(); ++index)
	{
		const YamlLayer &layer = layers[index];
		try
		{
			const YAML::Node document = layer.pTree != nullptr ? *layer.pTree : Load(layer.text, root);
			Reader reader{root};
			const bool versioned =
			    layer.pTree == nullptr || !document.IsMap() || document[std::string{kVersionKey}];
			const YAML::Node current =
			    versioned ? reader.Current(document, expected, migrations) : document;
			if (index == 0)
				merged.emplace(current);
			else
				merged.emplace(reader.Patch(*merged, current, true));
		}
		catch (const std::runtime_error &error)
		{
			throw FormatError{std::format("{}: {}", layer.name, error.what())};
		}
	}

	entt::meta_any value = Detail::Construct(type, "YamlArchive", root);
	const auto named = [&layers](const FormatError &error)
	{
		const std::string names =
		    Core::Join(layers, ", ", [](const YamlLayer &layer) { return layer.name; });
		return FormatError{std::format("{}: {}", names, error.what())};
	};
	Check check;
	if (pCheck != nullptr)
		check = {
		    [&](const FormatError &fault) { pCheck->fault(named(fault)); }, pCheck->exists,
		    pCheck->unread};
	try
	{
		Reader reader{root, pCheck != nullptr ? &check : nullptr};
		reader.Root(value, *merged, expected, nullptr);
	}
	catch (const FormatError &error)
	{
		throw named(error);
	}
	return value;
}
} // namespace


entt::meta_any YamlArchive::Read(
    std::string_view text, const entt::meta_type &type, FormatVersion expected)
{
	return ReadDocument(text, type, expected, nullptr);
}


entt::meta_any YamlArchive::Read(
    std::string_view text, const entt::meta_type &type, const YamlMigrations &migrations)
{
	Detail::CheckChain(migrations.Format(), Detail::RootName(type), "YamlArchive");
	return ReadDocument(text, type, migrations.Current(), &migrations);
}
} // namespace Jettison::Serialise

namespace Jettison::Serialise
{
entt::meta_any YamlArchive::ReadLayered(
    std::span<const YamlLayer> layers, const entt::meta_type &type, FormatVersion expected,
    const Check *pCheck)
{
	return ReadLayers(layers, type, expected, nullptr, pCheck);
}


entt::meta_any YamlArchive::ReadLayered(
    std::span<const YamlLayer> layers, const entt::meta_type &type, const YamlMigrations &migrations,
    const Check *pCheck)
{
	Detail::CheckChain(migrations.Format(), Detail::RootName(type), "YamlArchive");
	return ReadLayers(layers, type, migrations.Current(), &migrations, pCheck);
}


std::vector<YamlLayer> LayersOf(const Vfs::PatchedFile &file)
{
	std::vector<YamlLayer> layers;
	layers.reserve(file.layers.size());
	for (const Vfs::PatchedLayer &layer : file.layers)
		layers.push_back({layer.name, Core::AsText(layer.bytes)});
	return layers;
}
} // namespace Jettison::Serialise
