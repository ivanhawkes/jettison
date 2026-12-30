#include "Shape.h"

#include <jettison/core/Text.h>
#include <jettison/reflect/Reflect.h>
#include <jettison/serialise/Archive.h>
#include <jettison/serialise/Json.h>

#include <cstddef>
#include <cstdint>
#include <format>
#include <string>
#include <string_view>
#include <utility>

namespace Jettison::Serialise
{
namespace
{
using Detail::Kind;
using Detail::Path;
using Detail::Shape;


class JsonWriter
{
  public:
	void Value(const entt::meta_any &value)
	{
		const Shape shape = Detail::ShapeOf(value.type(), m_path);
		switch (shape.kind)
		{
			case Kind::Bool:
			case Kind::Signed:
			case Kind::Unsigned:
			case Kind::Float: Leaf(shape, static_cast<const std::byte *>(shape.view(value))); return;
			case Kind::String:
				m_text += Core::JsonQuote(*static_cast<const std::string *>(shape.view(value)));
				return;
			case Kind::Enum:
			{
				const std::string_view name = Reflect::EnumName(value);
				if (name.empty())
					throw UnsupportedTypeError{std::format(
					    "ToJson: {}: the value is not an enumerator registered for '{}'", m_path.Text(),
					    value.type().name())};
				m_text += Core::JsonQuote(name);
				return;
			}
			case Kind::Class: Fields(value); return;
			case Kind::Sequence: Sequence(value); return;
			case Kind::Map: Map(value); return;
			case Kind::Optional:
				if (shape.optional->hasValue(value))
					Value(shape.optional->value(value));
				else
					m_text += kNull;
				return;
			case Kind::Tree:
				throw UnsupportedTypeError{
				    std::format("ToJson: {}: a YamlTree is written as YAML alone", m_path.Text())};
		}
	}


	std::string Text() &&
	{
		return std::move(m_text);
	}

  private:
	static constexpr std::string_view kNull = "null";

	void Fields(const entt::meta_any &value)
	{
		m_text += '{';
		for (const auto &[id, field] : value.type().data())
		{
			const entt::meta_any member = field.get(value);
			if (Detail::IsEmptyOptional(member))
				continue;
			Key(field.name());
			const auto scope = m_path.Field(field.name());
			Value(member);
		}
		m_text += '}';
	}


	void Map(const entt::meta_any &value)
	{
		m_text += '{';
		for (const Detail::MapEntry &entry : Detail::MapEntries(value, m_path))
		{
			Key(entry.text);
			const auto scope = m_path.Field(entry.text);
			Value(entry.value);
		}
		m_text += '}';
	}


	void Sequence(const entt::meta_any &value)
	{
		// begin() is not const on a container, even one over a const value.
		entt::meta_sequence_container elements = value.as_sequence_container();
		m_text += '[';
		std::size_t index = 0;
		for (const entt::meta_any element : elements)
		{
			Separate();
			const auto scope = m_path.Element(index++);
			Value(element);
		}
		m_text += ']';
	}


	void Leaf(const Shape &shape, const std::byte *bytes)
	{
		if (shape.count > 1)
			m_text += '[';
		for (std::uint8_t index = 0; index < shape.count; ++index)
		{
			if (index > 0)
				m_text += ", ";
			const std::string text =
			    Detail::ComponentText(shape, bytes + std::size_t{index} * shape.width);

			// .nan, .inf or -.inf: a finite number has a digit before its point.
			m_text += text.starts_with('.') || text.starts_with("-.") ? kNull : text;
		}
		if (shape.count > 1)
			m_text += ']';
	}


	void Key(std::string_view name)
	{
		Separate();
		m_text += Core::JsonQuote(name);
		m_text += ": ";
	}


	// Before each entry but the first of the object or list it is in.
	void Separate()
	{
		if (!m_text.ends_with('{') && !m_text.ends_with('['))
			m_text += ", ";
	}

	std::string m_text;
	Path m_path{"the value"};
};
} // namespace


std::string ToJson(const entt::meta_any &value)
{
	JsonWriter writer;
	writer.Value(value);
	return std::move(writer).Text();
}
} // namespace Jettison::Serialise
