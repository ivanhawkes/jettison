# Writes OUTPUT, the header that holds the hash of PROGRAM (CMakeLists.txt): only when it is another, so that a
# program linked again to the same bytes compiles nothing.
file(SHA256 "${PROGRAM}" hash)
file(CONFIGURE OUTPUT "${OUTPUT}" @ONLY CONTENT [[
#pragma once

#include <string_view>

namespace Jettison::Cook
{
// The code that makes a picture's KTX 2 (source/tools/cook/CMakeLists.txt), by its hash.
inline constexpr std::string_view kTextureCode = "@hash@";
} // namespace Jettison::Cook
]])
