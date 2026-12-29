#include "Shape.h"

#include <jettison/core/Text.h>
#include <jettison/reflect/Reflect.h>
#include <jettison/serialise/Archive.h>
#include <jettison/serialise/Describe.h>

#include <algorithm>
#include <format>
#include <string>
#include <vector>

namespace Jettison::Serialise
{
namespace
{
using Detail::Kind;
using Detail::Path;
using Reflect::Attribute;


std::string EnumeratorsOf(const entt::meta_type &type)
{
	return Core::Join(type.data(), ", ", [](const auto &entry) { return entry.second.name(); });
}


class Describer
{
  public:
	void Add(const entt::meta_type &type)
	{
		if (std::ranges::find(m_types, type) == m_types.end())
			m_types.push_back(type);
	}


	std::string Text()
	{
		std::string text;

		// By index: a class's fields add the classes they hold.
		for (std::size_t index = 0; index < m_types.size(); ++index)
			text += (index == 0 ? "" : "\n") + ClassText(entt::meta_type{m_types[index]});
		return text;
	}

  private:
	std::string ClassText(const entt::meta_type &type)
	{
		const Path path{Detail::RootName(type)};
		const entt::meta_any made = Detail::Construct(type, "Describe", type.name());
		std::string text = std::format("{}\n", type.name());
		for (const entt::meta_data &field : Reflect::Fields(type, Attribute::Saved))
		{
			text += std::format("  {}: {}", field.name(), TypeText(field.type(), path));
			const Attribute attributes = Reflect::AttributesOf(field);
			if (Reflect::HasAll(attributes, Attribute::File))
				text += ", a file's virtual path";
			if (const Reflect::Limits *pLimits = Reflect::LimitsOf(field))
				text += ", " + pLimits->Text();
			if (Reflect::HasAll(attributes, Attribute::Alone))
				text += ", which may be given alone for the whole";
			text += DefaultText(field.get(made)) + '\n';
		}
		return text;
	}


	std::string TypeText(const entt::meta_type &type, const Path &path)
	{
		const Detail::Shape shape = Detail::ShapeOf(type, path);
		switch (shape.kind)
		{
			case Kind::Enum: return "one of " + EnumeratorsOf(type);
			case Kind::Class: Add(type); return std::string{type.name()};
			case Kind::Optional: return "optional " + TypeText(shape.optional->valueType(), path);
			case Kind::Tree: return "any YAML";
			case Kind::Sequence:
			{
				// One that cannot be cleared is a std::array, of its own length.
				entt::meta_any held = type.construct();
				entt::meta_sequence_container elements = held.as_sequence_container();
				const std::string element = TypeText(elements.value_type(), path);
				return elements.clear() ? "list of " + element
				                        : std::format("list of {} {}", elements.size(), element);
			}
			case Kind::Map:
			{
				entt::meta_any held = type.construct();
				const entt::meta_associative_container entries = held.as_associative_container();
				return std::format(
				    "map from {} to {}", TypeText(entries.key_type(), path),
				    TypeText(entries.mapped_type(), path));
			}
			default: return Reflect::LeafOf(type)->name;
		}
	}


	// " = 800"; nothing for an empty value, or for a class that is as its own block has it.
	static std::string DefaultText(const entt::meta_any &value)
	{
		if (Detail::IsEmptyOptional(value))
			return {};
		const std::string text = Detail::OnOneLine(value);
		const bool isEmpty = text.empty() || text == "\"\"" || text == "[]" || text == "{}";
		const bool isItsOwn = value.type().is_class() && Reflect::RegisteredType(value.type()) &&
		                      text == Detail::OnOneLine(value.type().construct());
		return isEmpty || isItsOwn ? std::string{} : " = " + text;
	}

	std::vector<entt::meta_type> m_types;
};
} // namespace


std::string DescribeTypes(std::span<const entt::meta_type> types)
{
	Describer describer;
	for (const entt::meta_type &type : types)
		describer.Add(type);
	return describer.Text();
}
} // namespace Jettison::Serialise
