#include <jettison/core/Text.h>

namespace Jettison::Core
{
std::optional<bool> ParseSwitch(std::string_view text)
{
	if (text == "true" || text == "on" || text == "1")
		return true;
	if (text == "false" || text == "off" || text == "0")
		return false;
	return std::nullopt;
}
} // namespace Jettison::Core
