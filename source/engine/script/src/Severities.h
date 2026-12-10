#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

#include <jettison/core/Log.h>

namespace Jettison::Script
{
// The severities a script logs at, by the number it passes jettison_log, which is its place here: what
// the C and Rust bindings name, and the log's severity for each. A number past either end is the
// nearest one's.
struct ScriptSeverity
{
	std::string_view name;
	Core::Severity severity;
};

inline constexpr std::array kScriptSeverities{
    ScriptSeverity{"JETTISON_DEBUG", Core::Severity::Debug},
    ScriptSeverity{"JETTISON_INFO", Core::Severity::Info},
    ScriptSeverity{"JETTISON_WARNING", Core::Severity::Warning},
    ScriptSeverity{"JETTISON_ERROR", Core::Severity::Error},
};
} // namespace Jettison::Script
