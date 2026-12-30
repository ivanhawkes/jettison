#include "Shape.h"

#include <jettison/core/Text.h>
#include <jettison/serialise/Archive.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <format>
#include <optional>
#include <stdexcept>
#include <string>

namespace Jettison::Serialise::Detail
{
namespace
{
Kind KindOf(Reflect::LeafKind kind)
{
	switch (kind)
	{
		case Reflect::LeafKind::Bool: return Kind::Bool;
		case Reflect::LeafKind::Signed: return Kind::Signed;
		case Reflect::LeafKind::Float: return Kind::Float;
		case Reflect::LeafKind::String: return Kind::String;

		// An entity is written as its 32-bit identifier.
		case Reflect::LeafKind::Unsigned:
		case Reflect::LeafKind::Entity: return Kind::Unsigned;
	}
	return Kind::Unsigned;
}


template <typename T> std::string FormatFloat(T value)
{
	// YAML's spellings, which from_chars would not produce or accept.
	if (std::isnan(value))
		return ".nan";
	if (std::isinf(value))
		return value < 0 ? "-.inf" : ".inf";
	return Core::FormatShortest(value);
}
} // namespace


Shape ShapeOf(const entt::meta_type &type, const Path &path)
{
	if (!type)
		throw UnsupportedTypeError{std::format("Serialise: {}: there is no value", path.Text())};
	if (const std::optional<Reflect::Leaf> leaf = Reflect::LeafOf(type))
		return {KindOf(leaf->kind), leaf->width, leaf->count, leaf->view, leaf->make};
	if (const Reflect::OptionalTraits *optional = Reflect::FindOptional(type))
	{
		Shape shape{Kind::Optional};
		shape.optional = optional;
		return shape;
	}
	if (type.info() == entt::type_id<YamlTree>())
		return {Kind::Tree};
	if (type.is_enum())
	{
		if (!Reflect::RegisteredType(type))
			throw UnsupportedTypeError{std::format(
			    "Serialise: {}: enumeration '{}' is not registered with Reflect", path.Text(),
			    type.info().name())};
		return {Kind::Enum};
	}
	if (type.is_sequence_container())
		return {Kind::Sequence};
	if (type.is_associative_container())
		return {Kind::Map};
	if (type.is_class() && Reflect::RegisteredType(type))
		return {Kind::Class};
	throw UnsupportedTypeError{std::format(
	    "Serialise: {}: type '{}' is neither registered with Reflect nor one an archive writes",
	    path.Text(), type.info().name())};
}


std::string ComponentText(const Shape &shape, const std::byte *bytes)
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


void CheckMap(const entt::meta_associative_container &entries, const Path &path)
{
	if (!entries.mapped_type())
		throw UnsupportedTypeError{
		    std::format("Serialise: {}: a set is not one an archive writes, a map is", path.Text())};
	const Kind key = ShapeOf(entries.key_type(), path).kind;
	if (key != Kind::String && key != Kind::Enum)
		throw UnsupportedTypeError{std::format(
		    "Serialise: {}: a map's key is a string or an enumeration, not '{}'", path.Text(),
		    entries.key_type().info().name())};
}


std::string KeyText(const entt::meta_any &key)
{
	if (const auto *pText = key.try_cast<const std::string>())
		return *pText;
	return std::string{Reflect::EnumName(key)};
}


std::vector<MapEntry> MapEntries(const entt::meta_any &map, const Path &path)
{
	// begin() is not const on a container, even one over a const value.
	entt::meta_associative_container entries = map.as_associative_container();
	CheckMap(entries, path);
	std::vector<MapEntry> sorted;
	sorted.reserve(entries.size());
	for (auto [key, value] : entries)
	{
		std::string text = KeyText(key);
		if (text.empty() && !key.try_cast<const std::string>())
			throw UnsupportedTypeError{std::format(
			    "Serialise: {}: a key is not an enumerator registered for '{}'", path.Text(),
			    key.type().name())};
		sorted.push_back({std::move(text), std::move(key), std::move(value)});
	}
	std::ranges::sort(sorted, {}, &MapEntry::text);
	return sorted;
}


entt::meta_any MapKey(const entt::meta_associative_container &entries, const std::string &text)
{
	if (entries.key_type().info() == entt::type_id<std::string>())
		return entt::meta_any{text};
	return Reflect::EnumValue(entries.key_type(), text);
}


std::string EnumeratorsOf(const entt::meta_type &type)
{
	return Core::Join(type.data(), ", ", [](const auto &entry) { return entry.second.name(); });
}


bool IsEmptyOptional(const entt::meta_any &value)
{
	const Reflect::OptionalTraits *optional = Reflect::FindOptional(value.type());
	return optional != nullptr && !optional->hasValue(value);
}


std::string Path::Text() const
{
	std::string text = m_root;
	for (const Segment &segment : m_segments)
	{
		if (segment.element)
			text += std::format("[{}]", segment.index);
		else
		{
			text += '.';
			text += segment.name;
		}
	}
	return text;
}


entt::meta_any Construct(const entt::meta_type &type, std::string_view archive, std::string_view root)
{
	entt::meta_any value = type.construct();
	if (!value)
		throw UnsupportedTypeError{
		    std::format("{}: {}: the type is not default constructible", archive, root)};
	return value;
}


void CheckChain(std::string_view format, std::string_view root, std::string_view archive)
{
	if (format != root)
		throw std::logic_error{
		    std::format("{}: the migrations of '{}' were given to read a '{}'", archive, format, root)};
}


std::string_view RootName(const entt::meta_type &type)
{
	if (!type || !type.is_class() || !Reflect::RegisteredType(type))
		throw UnsupportedTypeError{std::format(
		    "Serialise: an archive's root is a class registered with Reflect, not '{}'",
		    type ? type.info().name() : std::string_view{"nothing"})};
	return type.name();
}
} // namespace Jettison::Serialise::Detail
