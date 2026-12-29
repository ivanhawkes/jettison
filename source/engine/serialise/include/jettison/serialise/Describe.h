#pragma once

#include <span>
#include <string>

#include <entt/entt.hpp>

namespace Jettison::Serialise
{
// What an archive reads of these classes and of every class their fields hold, in the order they are
// met, from their registrations alone, so there is no document to keep beside them. A class a block,
// its Saved fields a line each: the name as a file has it, the type, the limits and the default.
//
//   Scene.Light
//     type: one of point, spot = point
//     lumens: float, 0 or more = 800
//     range: optional float, above 0
//
// Throws UnsupportedTypeError for a type no archive reads.
std::string DescribeTypes(std::span<const entt::meta_type> types);
} // namespace Jettison::Serialise
