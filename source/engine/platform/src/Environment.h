#pragma once

#include <filesystem>
#include <functional>
#include <optional>
#include <string>

#include <jettison/platform/Paths.h>

namespace Jettison::Platform
{
// An environment variable's value, or nothing when it is unset.
using EnvironmentLookup = std::function<std::optional<std::string>(const char *name)>;

// Paths.h's, from the variables environment returns, so the tests do not depend on the machine's.
Paths ResolvePaths(const std::filesystem::path &applicationName, const EnvironmentLookup &environment);

std::filesystem::path ResolvePath(
    Directory directory, const std::filesystem::path &applicationName,
    const EnvironmentLookup &environment);
} // namespace Jettison::Platform
