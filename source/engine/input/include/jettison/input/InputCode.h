#pragma once

#include <compare>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Jettison::Input
{
// Where an input comes from. Codes are GLFW's numbers (GLFW_KEY_*, GLFW_MOUSE_BUTTON_*,
// GLFW_GAMEPAD_BUTTON_*, GLFW_GAMEPAD_AXIS_*), so the shell feeds them through unchanged and
// this module does not include GLFW; the shell checks a sample of them against GLFW's headers.
// Mouse axes are this module's: 0 and 1 are the cursor's motion in pixels since the last poll, 2
// and 3 the wheel's, in GLFW's steps. The gamepad is the first one connected, through GLFW's
// mapping, or that of the player an action is read for (PlayerDevice). A joystick's axes and buttons
// are its raw ones, numbered as GLFW numbers them, its hats among the buttons after the rest (four
// each: up, right, down, left): a HOTAS is a stick, a throttle and pedals that are joysticks of their
// own, with axes no mapping names.
enum class Device : std::uint8_t
{
	Keyboard,
	MouseButton,
	MouseAxis,
	GamepadButton,
	GamepadAxis,
	JoystickButton,
	JoystickAxis,
};

// What the player has in their hands: the keyboard and mouse are one, a gamepad is one, and the
// joysticks, a stick, a throttle and pedals, are one.
enum class DeviceGroup : std::uint8_t
{
	KeyboardMouse,
	Gamepad,
	Joystick,
};

DeviceGroup GroupOf(Device device);

// GLFW's joysticks, GLFW_JOYSTICK_1 to GLFW_JOYSTICK_16.
inline constexpr std::uint8_t kJoystickCount = 16;

struct InputCode
{
	Device device{Device::Keyboard};
	std::int32_t code{0};

	// Which joystick, numbered from 0, for a joystick's button or axis; 0 otherwise. JoystickMap
	// (Joysticks.h) says which connected device answers to a number.
	std::uint8_t joystick{0};

	friend auto operator<=>(const InputCode &, const InputCode &) = default;
};

// Whether the input moves both ways from a centre: a stick's, a joystick's or the mouse's axis, not a
// trigger.
bool IsTwoWay(InputCode input);

namespace Joysticks
{
// A joystick's axis or button, the joystick numbered from 0 as InputCode has it.
constexpr InputCode Axis(std::uint8_t joystick, std::int32_t axis)
{
	return {Device::JoystickAxis, axis, joystick};
}

constexpr InputCode Button(std::uint8_t joystick, std::int32_t button)
{
	return {Device::JoystickButton, button, joystick};
}
} // namespace Joysticks

namespace Keys
{
inline constexpr InputCode Space{Device::Keyboard, 32};
inline constexpr InputCode Apostrophe{Device::Keyboard, 39};
inline constexpr InputCode Comma{Device::Keyboard, 44};
inline constexpr InputCode Minus{Device::Keyboard, 45};
inline constexpr InputCode Period{Device::Keyboard, 46};
inline constexpr InputCode Slash{Device::Keyboard, 47};
inline constexpr InputCode Semicolon{Device::Keyboard, 59};
inline constexpr InputCode Equal{Device::Keyboard, 61};
inline constexpr InputCode LeftBracket{Device::Keyboard, 91};
inline constexpr InputCode Backslash{Device::Keyboard, 92};
inline constexpr InputCode RightBracket{Device::Keyboard, 93};
inline constexpr InputCode GraveAccent{Device::Keyboard, 96};
inline constexpr InputCode Escape{Device::Keyboard, 256};
inline constexpr InputCode Enter{Device::Keyboard, 257};
inline constexpr InputCode Tab{Device::Keyboard, 258};
inline constexpr InputCode Backspace{Device::Keyboard, 259};
inline constexpr InputCode Insert{Device::Keyboard, 260};
inline constexpr InputCode Delete{Device::Keyboard, 261};
inline constexpr InputCode Right{Device::Keyboard, 262};
inline constexpr InputCode Left{Device::Keyboard, 263};
inline constexpr InputCode Down{Device::Keyboard, 264};
inline constexpr InputCode Up{Device::Keyboard, 265};
inline constexpr InputCode PageUp{Device::Keyboard, 266};
inline constexpr InputCode PageDown{Device::Keyboard, 267};
inline constexpr InputCode Home{Device::Keyboard, 268};
inline constexpr InputCode End{Device::Keyboard, 269};
inline constexpr InputCode CapsLock{Device::Keyboard, 280};
inline constexpr InputCode ScrollLock{Device::Keyboard, 281};
inline constexpr InputCode NumLock{Device::Keyboard, 282};
inline constexpr InputCode PrintScreen{Device::Keyboard, 283};
inline constexpr InputCode Pause{Device::Keyboard, 284};
inline constexpr InputCode KeypadDecimal{Device::Keyboard, 330};
inline constexpr InputCode KeypadDivide{Device::Keyboard, 331};
inline constexpr InputCode KeypadMultiply{Device::Keyboard, 332};
inline constexpr InputCode KeypadSubtract{Device::Keyboard, 333};
inline constexpr InputCode KeypadAdd{Device::Keyboard, 334};
inline constexpr InputCode KeypadEnter{Device::Keyboard, 335};
inline constexpr InputCode KeypadEqual{Device::Keyboard, 336};
inline constexpr InputCode LeftShift{Device::Keyboard, 340};
inline constexpr InputCode LeftControl{Device::Keyboard, 341};
inline constexpr InputCode LeftAlt{Device::Keyboard, 342};
inline constexpr InputCode LeftSuper{Device::Keyboard, 343};
inline constexpr InputCode RightShift{Device::Keyboard, 344};
inline constexpr InputCode RightControl{Device::Keyboard, 345};
inline constexpr InputCode RightAlt{Device::Keyboard, 346};
inline constexpr InputCode RightSuper{Device::Keyboard, 347};
inline constexpr InputCode Menu{Device::Keyboard, 348};
inline constexpr InputCode F1{Device::Keyboard, 290};
inline constexpr InputCode F2{Device::Keyboard, 291};
inline constexpr InputCode F3{Device::Keyboard, 292};
inline constexpr InputCode F4{Device::Keyboard, 293};
inline constexpr InputCode F5{Device::Keyboard, 294};
inline constexpr InputCode F6{Device::Keyboard, 295};
inline constexpr InputCode F7{Device::Keyboard, 296};
inline constexpr InputCode F8{Device::Keyboard, 297};
inline constexpr InputCode F9{Device::Keyboard, 298};
inline constexpr InputCode F10{Device::Keyboard, 299};
inline constexpr InputCode Keypad0{Device::Keyboard, 320};

// The F-keys GLFW numbers in order from F1; the keypad's digits run likewise from Keypad0.
inline constexpr std::int32_t kFunctionKeys = 25;

// A letter or digit key: GLFW's code for one is its ASCII, upper case for a letter.
constexpr InputCode Character(char character)
{
	return {Device::Keyboard, character >= 'a' && character <= 'z' ? character - 'a' + 'A' : character};
}
} // namespace Keys

// The gamepad's buttons and axes, named as GLFW's mapping names them, an Xbox controller's letters.
namespace Gamepad
{
inline constexpr InputCode A{Device::GamepadButton, 0};
inline constexpr InputCode B{Device::GamepadButton, 1};
inline constexpr InputCode X{Device::GamepadButton, 2};
inline constexpr InputCode Y{Device::GamepadButton, 3};
inline constexpr InputCode LeftBumper{Device::GamepadButton, 4};
inline constexpr InputCode RightBumper{Device::GamepadButton, 5};
inline constexpr InputCode Back{Device::GamepadButton, 6};
inline constexpr InputCode Start{Device::GamepadButton, 7};
inline constexpr InputCode Guide{Device::GamepadButton, 8};
inline constexpr InputCode LeftThumb{Device::GamepadButton, 9};
inline constexpr InputCode RightThumb{Device::GamepadButton, 10};
inline constexpr InputCode DpadUp{Device::GamepadButton, 11};
inline constexpr InputCode DpadRight{Device::GamepadButton, 12};
inline constexpr InputCode DpadDown{Device::GamepadButton, 13};
inline constexpr InputCode DpadLeft{Device::GamepadButton, 14};
inline constexpr InputCode LeftX{Device::GamepadAxis, 0};
inline constexpr InputCode LeftY{Device::GamepadAxis, 1};
inline constexpr InputCode RightX{Device::GamepadAxis, 2};
inline constexpr InputCode RightY{Device::GamepadAxis, 3};
inline constexpr InputCode LeftTrigger{Device::GamepadAxis, 4};
inline constexpr InputCode RightTrigger{Device::GamepadAxis, 5};
} // namespace Gamepad

// An input as text, for settings files: "Key.W", "Key.Escape", "Mouse.Left", "MouseAxis.X",
// "Gamepad.A", "GamepadAxis.LeftY", "Joystick1.Axis2", "Joystick2.Button14". A code with no name is
// written by number, "Key.#161", and read back the same way. Joysticks are numbered from 1 in text,
// as GLFW names them, and their axes and buttons from 0, as GLFW's arrays have them.
std::string FormatInput(InputCode input);

std::optional<InputCode> ParseInput(std::string_view text);

// One way to drive an action.
//
// A button action is pressed while any of its bindings reads at least 0.5. An axis action is the
// sum of its bindings, clamped to [-1, 1]; a vector action sums each component without a clamp,
// so mouse motion comes through whole. A binding reads its input (1 for a button held, the value
// for an axis), minus its negative input if it has one, which is how two keys make an axis, then
// times its scale. A level inside the dead zone is 0, and one outside it starts again from 0 at its
// edge, reaching 1 at 1; relative motion, the mouse's, has no dead zone.
struct Binding
{
	InputCode input{};
	std::optional<InputCode> negative{};
	float scale{1.0f};
	float deadZone{0.0f};

	// For a vector action: 0 drives x, 1 drives y.
	std::uint8_t component{0};

	friend bool operator==(const Binding &, const Binding &) = default;
};

// Whether a binding may have the dead zone: from 0 up to, and not including, 1.
bool IsDeadZone(float deadZone);

// Bindings as text, comma-separated: "Key.W/Key.S", "y:GamepadAxis.LeftY*-1~0.15" for component,
// scale and dead zone. The empty string is no bindings. ParseBindings returns nothing for text
// that is not bindings.
std::string FormatBindings(const std::vector<Binding> &bindings);

std::optional<std::vector<Binding>> ParseBindings(std::string_view text);
} // namespace Jettison::Input
