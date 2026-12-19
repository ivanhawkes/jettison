#include <jettison/input/InputCode.h>

#include <array>
#include <format>
#include <memory>
#include <span>
#include <utility>

#include <jettison/core/Text.h>

namespace Jettison::Input
{
namespace
{
// The keypad's digit keys, 0 to 9.
constexpr std::int32_t kDigits = 10;

struct Named
{
	std::int32_t code;
	std::string_view name;
};

// GLFW's names, without the prefixes. Letters, digits and F-keys are made by rule below.
constexpr std::array kKeys{
    Named{Keys::Space.code, "Space"},
    Named{Keys::Apostrophe.code, "Apostrophe"},
    Named{Keys::Comma.code, "Comma"},
    Named{Keys::Minus.code, "Minus"},
    Named{Keys::Period.code, "Period"},
    Named{Keys::Slash.code, "Slash"},
    Named{Keys::Semicolon.code, "Semicolon"},
    Named{Keys::Equal.code, "Equal"},
    Named{Keys::LeftBracket.code, "LeftBracket"},
    Named{Keys::Backslash.code, "Backslash"},
    Named{Keys::RightBracket.code, "RightBracket"},
    Named{Keys::GraveAccent.code, "GraveAccent"},
    Named{Keys::Escape.code, "Escape"},
    Named{Keys::Enter.code, "Enter"},
    Named{Keys::Tab.code, "Tab"},
    Named{Keys::Backspace.code, "Backspace"},
    Named{Keys::Insert.code, "Insert"},
    Named{Keys::Delete.code, "Delete"},
    Named{Keys::Right.code, "Right"},
    Named{Keys::Left.code, "Left"},
    Named{Keys::Down.code, "Down"},
    Named{Keys::Up.code, "Up"},
    Named{Keys::PageUp.code, "PageUp"},
    Named{Keys::PageDown.code, "PageDown"},
    Named{Keys::Home.code, "Home"},
    Named{Keys::End.code, "End"},
    Named{Keys::CapsLock.code, "CapsLock"},
    Named{Keys::ScrollLock.code, "ScrollLock"},
    Named{Keys::NumLock.code, "NumLock"},
    Named{Keys::PrintScreen.code, "PrintScreen"},
    Named{Keys::Pause.code, "Pause"},
    Named{Keys::KeypadDecimal.code, "KeypadDecimal"},
    Named{Keys::KeypadDivide.code, "KeypadDivide"},
    Named{Keys::KeypadMultiply.code, "KeypadMultiply"},
    Named{Keys::KeypadSubtract.code, "KeypadSubtract"},
    Named{Keys::KeypadAdd.code, "KeypadAdd"},
    Named{Keys::KeypadEnter.code, "KeypadEnter"},
    Named{Keys::KeypadEqual.code, "KeypadEqual"},
    Named{Keys::LeftShift.code, "LeftShift"},
    Named{Keys::LeftControl.code, "LeftControl"},
    Named{Keys::LeftAlt.code, "LeftAlt"},
    Named{Keys::LeftSuper.code, "LeftSuper"},
    Named{Keys::RightShift.code, "RightShift"},
    Named{Keys::RightControl.code, "RightControl"},
    Named{Keys::RightAlt.code, "RightAlt"},
    Named{Keys::RightSuper.code, "RightSuper"},
    Named{Keys::Menu.code, "Menu"},
};
constexpr std::array kMouseButtons{Named{0, "Left"}, Named{1, "Right"}, Named{2, "Middle"}};
constexpr std::array kMouseAxes{Named{0, "X"}, Named{1, "Y"}, Named{2, "WheelX"}, Named{3, "WheelY"}};
constexpr std::array kGamepadButtons{
    Named{Gamepad::A.code, "A"},
    Named{Gamepad::B.code, "B"},
    Named{Gamepad::X.code, "X"},
    Named{Gamepad::Y.code, "Y"},
    Named{Gamepad::LeftBumper.code, "LeftBumper"},
    Named{Gamepad::RightBumper.code, "RightBumper"},
    Named{Gamepad::Back.code, "Back"},
    Named{Gamepad::Start.code, "Start"},
    Named{Gamepad::Guide.code, "Guide"},
    Named{Gamepad::LeftThumb.code, "LeftThumb"},
    Named{Gamepad::RightThumb.code, "RightThumb"},
    Named{Gamepad::DpadUp.code, "DpadUp"},
    Named{Gamepad::DpadRight.code, "DpadRight"},
    Named{Gamepad::DpadDown.code, "DpadDown"},
    Named{Gamepad::DpadLeft.code, "DpadLeft"},
};
constexpr std::array kGamepadAxes{
    Named{Gamepad::LeftX.code, "LeftX"},
    Named{Gamepad::LeftY.code, "LeftY"},
    Named{Gamepad::RightX.code, "RightX"},
    Named{Gamepad::RightY.code, "RightY"},
    Named{Gamepad::LeftTrigger.code, "LeftTrigger"},
    Named{Gamepad::RightTrigger.code, "RightTrigger"},
};

struct DeviceNames
{
	Device device;
	std::string_view prefix;
	std::span<const Named> names;
};

constexpr std::array kDevices{
    DeviceNames{Device::Keyboard, "Key", kKeys},
    DeviceNames{Device::MouseButton, "Mouse", kMouseButtons},
    DeviceNames{Device::MouseAxis, "MouseAxis", kMouseAxes},
    DeviceNames{Device::GamepadButton, "Gamepad", kGamepadButtons},
    DeviceNames{Device::GamepadAxis, "GamepadAxis", kGamepadAxes},
};


std::optional<Binding> ParseBinding(std::string_view text)
{
	Binding binding;
	if (text.starts_with("x:") || text.starts_with("y:"))
	{
		binding.component = text.front() == 'x' ? 0 : 1;
		text.remove_prefix(2);
	}
	if (const std::size_t tilde = text.find('~'); tilde != std::string_view::npos)
	{
		const std::optional<float> deadZone = Core::ParseNumber<float>(text.substr(tilde + 1));
		if (!deadZone || !IsDeadZone(*deadZone))
			return std::nullopt;
		binding.deadZone = *deadZone;
		text = text.substr(0, tilde);
	}
	if (const std::size_t star = text.find('*'); star != std::string_view::npos)
	{
		const std::optional<float> scale = Core::ParseNumber<float>(text.substr(star + 1));
		if (!scale)
			return std::nullopt;
		binding.scale = *scale;
		text = text.substr(0, star);
	}
	if (const std::size_t slash = text.find('/'); slash != std::string_view::npos)
	{
		binding.negative = ParseInput(text.substr(slash + 1));
		if (!binding.negative)
			return std::nullopt;
		text = text.substr(0, slash);
	}
	const std::optional<InputCode> input = ParseInput(text);
	if (!input)
		return std::nullopt;
	binding.input = *input;
	return binding;
}
} // namespace


DeviceGroup GroupOf(Device device)
{
	switch (device)
	{
		case Device::Keyboard:
		case Device::MouseButton:
		case Device::MouseAxis: break;
		case Device::GamepadButton:
		case Device::GamepadAxis: return DeviceGroup::Gamepad;
		case Device::JoystickButton:
		case Device::JoystickAxis: return DeviceGroup::Joystick;
	}
	return DeviceGroup::KeyboardMouse;
}


bool IsTwoWay(InputCode input)
{
	return input.device == Device::JoystickAxis || input.device == Device::MouseAxis ||
	       (input.device == Device::GamepadAxis && input != Gamepad::LeftTrigger &&
	        input != Gamepad::RightTrigger);
}


std::string FormatInput(InputCode input)
{
	if (input.device == Device::JoystickAxis || input.device == Device::JoystickButton)
		return std::format(
		    "Joystick{}.{}{}", input.joystick + 1,
		    input.device == Device::JoystickAxis ? "Axis" : "Button", input.code);
	for (const DeviceNames &device : kDevices)
	{
		if (device.device != input.device)
			continue;
		if (input.device == Device::Keyboard)
		{
			if ((input.code >= 'A' && input.code <= 'Z') || (input.code >= '0' && input.code <= '9'))
				return std::format("Key.{}", static_cast<char>(input.code));
			if (input.code >= Keys::F1.code && input.code < Keys::F1.code + Keys::kFunctionKeys)
				return std::format("Key.F{}", input.code - Keys::F1.code + 1);
			if (input.code >= Keys::Keypad0.code && input.code < Keys::Keypad0.code + kDigits)
				return std::format("Key.Keypad{}", input.code - Keys::Keypad0.code);
		}
		for (const Named &named : device.names)
		{
			if (named.code == input.code)
				return std::format("{}.{}", device.prefix, named.name);
		}
		return std::format("{}.#{}", device.prefix, input.code);
	}
	return std::format("#{}.#{}", static_cast<int>(input.device), input.code);
}


std::optional<InputCode> ParseInput(std::string_view text)
{
	const std::size_t dot = text.find('.');
	if (dot == std::string_view::npos)
		return std::nullopt;
	const std::string_view prefix = text.substr(0, dot);
	const std::string_view name = text.substr(dot + 1);
	if (prefix.starts_with("Joystick"))
	{
		const std::optional<unsigned> number = Core::ParseNumber<unsigned>(prefix.substr(8));
		if (!number || *number < 1 || *number > kJoystickCount)
			return std::nullopt;
		const auto joystick = static_cast<std::uint8_t>(*number - 1);
		for (const auto [word, device] :
		     {std::pair{std::string_view{"Axis"}, Device::JoystickAxis},
		      std::pair{std::string_view{"Button"}, Device::JoystickButton}})
		{
			if (!name.starts_with(word))
				continue;
			if (const auto code = Core::ParseNumber<std::int32_t>(name.substr(word.size()));
			    code && *code >= 0)
				return InputCode{device, *code, joystick};
		}
		return std::nullopt;
	}
	for (const DeviceNames &device : kDevices)
	{
		if (device.prefix != prefix)
			continue;
		if (name.starts_with('#'))
		{
			const std::optional<std::int32_t> code = Core::ParseNumber<std::int32_t>(name.substr(1));
			if (!code)
				return std::nullopt;
			return InputCode{device.device, *code};
		}
		if (device.device == Device::Keyboard)
		{
			if (name.size() == 1 &&
			    ((name[0] >= 'A' && name[0] <= 'Z') || (name[0] >= '0' && name[0] <= '9')))
				return InputCode{Device::Keyboard, name[0]};
			if (const auto number = name.starts_with('F')
			                            ? Core::ParseNumber<std::int32_t>(name.substr(1))
			                            : std::nullopt;
			    number && *number >= 1 && *number <= Keys::kFunctionKeys)
				return InputCode{Device::Keyboard, Keys::F1.code + *number - 1};
			if (name.starts_with("Keypad") && name.size() == 7 && name[6] >= '0' && name[6] <= '9')
				return InputCode{Device::Keyboard, Keys::Keypad0.code + (name[6] - '0')};
		}
		for (const Named &named : device.names)
		{
			if (named.name == name)
				return InputCode{device.device, named.code};
		}
		return std::nullopt;
	}
	return std::nullopt;
}


bool IsDeadZone(float deadZone)
{
	return deadZone >= 0.0f && deadZone < 1.0f;
}


std::string FormatBindings(const std::vector<Binding> &bindings)
{
	std::string text;
	for (const Binding &binding : bindings)
	{
		if (!text.empty())
			text += ", ";
		if (binding.component != 0)
			text += "y:";
		text += FormatInput(binding.input);
		if (binding.negative)
			text += "/" + FormatInput(*binding.negative);
		if (binding.scale != 1.0f)
			text += "*" + Core::FormatShortest(binding.scale);
		if (binding.deadZone != 0.0f)
			text += "~" + Core::FormatShortest(binding.deadZone);
	}
	return text;
}


std::optional<std::vector<Binding>> ParseBindings(std::string_view text)
{
	std::vector<Binding> bindings;
	text = Core::Trim(text);
	if (text.empty())
		return bindings;
	for (;;)
	{
		const std::size_t comma = text.find(',');
		const std::optional<Binding> binding = ParseBinding(Core::Trim(text.substr(0, comma)));
		if (!binding)
			return std::nullopt;
		bindings.push_back(*binding);
		if (comma == std::string_view::npos)
			return bindings;
		text.remove_prefix(comma + 1);
	}
}
} // namespace Jettison::Input
