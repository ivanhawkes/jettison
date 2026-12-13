#include <jettison/ui/InputNames.h>

#include <cstdint>
#include <format>
#include <optional>
#include <string_view>

#include <jettison/input/InputCode.h>
#include <jettison/ui/StringTable.h>

namespace Jettison::Ui
{
std::string InputName(const StringTable &strings, const Input::HeardInput &input)
{
	using Input::Device;
	using Input::Keys::F1;
	using Input::Keys::Keypad0;
	constexpr std::int32_t kDigits = 10;
	const Input::InputCode code = input.input;
	const int joystick = code.joystick + 1;
	if (code.device == Device::JoystickAxis)
		return strings.Format("input.joystickAxis", joystick, code.code);
	if (code.device == Device::JoystickButton)
		return strings.Format("input.joystickButton", joystick, code.code);
	if (code.device == Device::Keyboard)
	{
		if ((code.code >= 'A' && code.code <= 'Z') || (code.code >= '0' && code.code <= '9'))
			return std::string(1, static_cast<char>(code.code));
		if (code.code >= F1.code && code.code < F1.code + Input::Keys::kFunctionKeys)
			return std::format("F{}", code.code - F1.code + 1);
		if (code.code >= Keypad0.code && code.code < Keypad0.code + kDigits)
			return strings.Format("input.keypadDigit", code.code - Keypad0.code);
	}
	std::string key = "input." + Input::FormatInput(code);
	if (Input::IsTwoWay(code))
		key += input.direction > 0 ? "Plus" : "Minus";
	if (const std::optional<std::string_view> name = strings.Find(key))
		return std::string{*name};

	// A key or button GLFW numbers and names no more than that; a mouse's are counted from one.
	if (code.device == Device::MouseButton)
		return strings.Format("input.mouseButton", code.code + 1);
	return strings.Format("input.numbered", code.code);
}
} // namespace Jettison::Ui
