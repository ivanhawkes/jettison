#pragma once

#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include <entt/entt.hpp>

namespace Jettison::Ui
{
namespace Detail
{
class PublishedState;
}

// The data model's name in a mod's document: data-model="game".
inline constexpr std::string_view kPublishedModel = "game";

// What a game publishes for mods to show (docs/ui.md, "A HUD mod with no code"): values of
// presentation's own, bound by address as a DataModel's are, which every mod's documents read and none
// can write. All of a value's fields are published with it. Made before the UI it is given to
// (UiSystem::Publish) and outlives it; a program with no UI lists it (Values).
class Published
{
  public:
	struct Value
	{
		std::string name;

		// What it is, for a mod's author: one line, with its unit.
		std::string about;
		entt::meta_type type;
	};

	Published();

	~Published();

	Published(const Published &) = delete;

	Published &operator=(const Published &) = delete;

	// The value outlives this. Throws std::logic_error for a name published twice, or that a document
	// could not say, for nothing said about it, for a type DataModel::Bind refuses, and once a UI has
	// it.
	template <typename T> void Bind(std::string_view name, const T *pValue, std::string_view about)
	{
		BindValue({std::string{name}, std::string{about}, entt::resolve<T>()}, pValue);
	}

	// The value has moved: the documents that read it are updated as the UI next updates.
	void Changed(std::string_view name);

	// In the order they were bound.
	std::vector<Value> Values() const;

	Detail::PublishedState &State()
	{
		return *m_pState;
	}

  private:
	void BindValue(Value value, const void *pValue);

	std::unique_ptr<Detail::PublishedState> m_pState;
};
} // namespace Jettison::Ui
