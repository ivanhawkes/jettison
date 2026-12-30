#pragma once

#include <string>

#include <entt/entt.hpp>

namespace Jettison::Serialise
{
// A value as JSON on one line, for a program or a model that asks what a game knows
// (docs/app-shell.md, "A model at a game"). It is written and never read back. The value is of any type
// an archive writes but a YamlTree, or a list or a map of them, and is written as YamlArchive writes
// it, but that:
//   every field registered is there, Saved or not, as a UI document may show each;
//   a number that is not finite is null, as JSON has none, and so is an empty optional in a list or a
//   map: one that is a field is left out.
// Throws UnsupportedTypeError.
std::string ToJson(const entt::meta_any &value);

template <typename T> std::string ToJson(const T &value)
{
	return ToJson(entt::forward_as_meta(value));
}
} // namespace Jettison::Serialise
