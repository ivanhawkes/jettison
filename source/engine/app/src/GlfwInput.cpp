#include "GlfwInput.h"

#include <GLFW/glfw3.h>

#include <jettison/ui/UiSystem.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <iterator>
#include <optional>
#include <span>
#include <utility>
#include <vector>

// Compiled into GLFW (source/external/glfw/JoystickPath.c).
extern "C" const char *jettisonGlfwJoystickPath(int joystick);

namespace Jettison::App
{
namespace
{
// The one window's events: which GlfwInput takes them, and the callbacks it was installed over.
GlfwInput *g_pTarget = nullptr;
GLFWscrollfun g_previousScroll = nullptr;
GLFWkeyfun g_previousKey = nullptr;
GLFWmousebuttonfun g_previousButton = nullptr;
GLFWcharfun g_previousChar = nullptr;
GLFWcursorposfun g_previousCursor = nullptr;


WindowEvent Pressed(WindowEvent::Kind kind, int code, int action, int mods)
{
	WindowEvent event;
	event.kind = kind;
	event.code = code;
	event.pressed = action != GLFW_RELEASE;
	event.shift = (mods & GLFW_MOD_SHIFT) != 0;
	event.control = (mods & GLFW_MOD_CONTROL) != 0;
	event.alt = (mods & GLFW_MOD_ALT) != 0;
	return event;
}

int RmlModifiers(const WindowEvent &event)
{
	return (event.shift ? Rml::Input::KM_SHIFT : 0) | (event.control ? Rml::Input::KM_CTRL : 0) |
	       (event.alt ? Rml::Input::KM_ALT : 0);
}

// The slot of the joystick read as the gamepad: the first that is one, since a stick or a throttle may
// be in the slots before it.
std::optional<std::uint8_t> GamepadSlot()
{
	for (std::uint8_t slot = 0; slot < Input::kJoystickCount; ++slot)
		if (glfwJoystickIsGamepad(GLFW_JOYSTICK_1 + slot) == GLFW_TRUE)
			return slot;
	return std::nullopt;
}

// One joystick's raw state, read once a feed: nothing for a slot with no joystick in it.
struct JoystickState
{
	bool read{false};
	std::span<const float> axes;
	std::span<const unsigned char> buttons;
};
} // namespace

// The input module names inputs by GLFW's numbers without including GLFW; these hold it to them, every
// key Input::Keys names, and the rules the letters, digits, F-keys and keypad digits are made by.
static_assert(Input::Keys::Space.code == GLFW_KEY_SPACE);
static_assert(Input::Keys::Apostrophe.code == GLFW_KEY_APOSTROPHE);
static_assert(Input::Keys::Comma.code == GLFW_KEY_COMMA);
static_assert(Input::Keys::Minus.code == GLFW_KEY_MINUS);
static_assert(Input::Keys::Period.code == GLFW_KEY_PERIOD);
static_assert(Input::Keys::Slash.code == GLFW_KEY_SLASH);
static_assert(Input::Keys::Semicolon.code == GLFW_KEY_SEMICOLON);
static_assert(Input::Keys::Equal.code == GLFW_KEY_EQUAL);
static_assert(Input::Keys::LeftBracket.code == GLFW_KEY_LEFT_BRACKET);
static_assert(Input::Keys::Backslash.code == GLFW_KEY_BACKSLASH);
static_assert(Input::Keys::RightBracket.code == GLFW_KEY_RIGHT_BRACKET);
static_assert(Input::Keys::GraveAccent.code == GLFW_KEY_GRAVE_ACCENT);
static_assert(Input::Keys::Escape.code == GLFW_KEY_ESCAPE);
static_assert(Input::Keys::Enter.code == GLFW_KEY_ENTER);
static_assert(Input::Keys::Tab.code == GLFW_KEY_TAB);
static_assert(Input::Keys::Backspace.code == GLFW_KEY_BACKSPACE);
static_assert(Input::Keys::Insert.code == GLFW_KEY_INSERT);
static_assert(Input::Keys::Delete.code == GLFW_KEY_DELETE);
static_assert(Input::Keys::Right.code == GLFW_KEY_RIGHT);
static_assert(Input::Keys::Left.code == GLFW_KEY_LEFT);
static_assert(Input::Keys::Down.code == GLFW_KEY_DOWN);
static_assert(Input::Keys::Up.code == GLFW_KEY_UP);
static_assert(Input::Keys::PageUp.code == GLFW_KEY_PAGE_UP);
static_assert(Input::Keys::PageDown.code == GLFW_KEY_PAGE_DOWN);
static_assert(Input::Keys::Home.code == GLFW_KEY_HOME);
static_assert(Input::Keys::End.code == GLFW_KEY_END);
static_assert(Input::Keys::CapsLock.code == GLFW_KEY_CAPS_LOCK);
static_assert(Input::Keys::ScrollLock.code == GLFW_KEY_SCROLL_LOCK);
static_assert(Input::Keys::NumLock.code == GLFW_KEY_NUM_LOCK);
static_assert(Input::Keys::PrintScreen.code == GLFW_KEY_PRINT_SCREEN);
static_assert(Input::Keys::Pause.code == GLFW_KEY_PAUSE);
static_assert(Input::Keys::KeypadDecimal.code == GLFW_KEY_KP_DECIMAL);
static_assert(Input::Keys::KeypadDivide.code == GLFW_KEY_KP_DIVIDE);
static_assert(Input::Keys::KeypadMultiply.code == GLFW_KEY_KP_MULTIPLY);
static_assert(Input::Keys::KeypadSubtract.code == GLFW_KEY_KP_SUBTRACT);
static_assert(Input::Keys::KeypadAdd.code == GLFW_KEY_KP_ADD);
static_assert(Input::Keys::KeypadEnter.code == GLFW_KEY_KP_ENTER);
static_assert(Input::Keys::KeypadEqual.code == GLFW_KEY_KP_EQUAL);
static_assert(Input::Keys::LeftShift.code == GLFW_KEY_LEFT_SHIFT);
static_assert(Input::Keys::LeftControl.code == GLFW_KEY_LEFT_CONTROL);
static_assert(Input::Keys::LeftAlt.code == GLFW_KEY_LEFT_ALT);
static_assert(Input::Keys::LeftSuper.code == GLFW_KEY_LEFT_SUPER);
static_assert(Input::Keys::RightShift.code == GLFW_KEY_RIGHT_SHIFT);
static_assert(Input::Keys::RightControl.code == GLFW_KEY_RIGHT_CONTROL);
static_assert(Input::Keys::RightAlt.code == GLFW_KEY_RIGHT_ALT);
static_assert(Input::Keys::RightSuper.code == GLFW_KEY_RIGHT_SUPER);
static_assert(Input::Keys::Menu.code == GLFW_KEY_MENU);
static_assert(Input::Keys::F1.code == GLFW_KEY_F1 && Input::Keys::F2.code == GLFW_KEY_F2);
static_assert(Input::Keys::F3.code == GLFW_KEY_F3 && Input::Keys::F4.code == GLFW_KEY_F4);
static_assert(Input::Keys::F5.code == GLFW_KEY_F5 && Input::Keys::F6.code == GLFW_KEY_F6);
static_assert(Input::Keys::F7.code == GLFW_KEY_F7 && Input::Keys::F8.code == GLFW_KEY_F8);
static_assert(Input::Keys::F9.code == GLFW_KEY_F9 && Input::Keys::F10.code == GLFW_KEY_F10);
static_assert(GLFW_KEY_F25 == Input::Keys::F1.code + Input::Keys::kFunctionKeys - 1);
static_assert(
    GLFW_KEY_KP_0 == Input::Keys::Keypad0.code && GLFW_KEY_KP_9 == Input::Keys::Keypad0.code + 9);
static_assert(
    Input::Keys::Character('w').code == GLFW_KEY_W && Input::Keys::Character('7').code == GLFW_KEY_7);
static_assert(GLFW_MOUSE_BUTTON_LEFT == 0 && GLFW_MOUSE_BUTTON_MIDDLE == 2);
static_assert(Input::Gamepad::A.code == GLFW_GAMEPAD_BUTTON_A);
static_assert(Input::Gamepad::B.code == GLFW_GAMEPAD_BUTTON_B);
static_assert(Input::Gamepad::X.code == GLFW_GAMEPAD_BUTTON_X);
static_assert(Input::Gamepad::Y.code == GLFW_GAMEPAD_BUTTON_Y);
static_assert(Input::Gamepad::LeftBumper.code == GLFW_GAMEPAD_BUTTON_LEFT_BUMPER);
static_assert(Input::Gamepad::RightBumper.code == GLFW_GAMEPAD_BUTTON_RIGHT_BUMPER);
static_assert(Input::Gamepad::Back.code == GLFW_GAMEPAD_BUTTON_BACK);
static_assert(Input::Gamepad::Start.code == GLFW_GAMEPAD_BUTTON_START);
static_assert(Input::Gamepad::Guide.code == GLFW_GAMEPAD_BUTTON_GUIDE);
static_assert(Input::Gamepad::LeftThumb.code == GLFW_GAMEPAD_BUTTON_LEFT_THUMB);
static_assert(Input::Gamepad::RightThumb.code == GLFW_GAMEPAD_BUTTON_RIGHT_THUMB);
static_assert(Input::Gamepad::DpadUp.code == GLFW_GAMEPAD_BUTTON_DPAD_UP);
static_assert(Input::Gamepad::DpadRight.code == GLFW_GAMEPAD_BUTTON_DPAD_RIGHT);
static_assert(Input::Gamepad::DpadDown.code == GLFW_GAMEPAD_BUTTON_DPAD_DOWN);
static_assert(Input::Gamepad::DpadLeft.code == GLFW_GAMEPAD_BUTTON_DPAD_LEFT);
static_assert(Input::Gamepad::LeftX.code == GLFW_GAMEPAD_AXIS_LEFT_X);
static_assert(Input::Gamepad::LeftY.code == GLFW_GAMEPAD_AXIS_LEFT_Y);
static_assert(Input::Gamepad::RightX.code == GLFW_GAMEPAD_AXIS_RIGHT_X);
static_assert(Input::Gamepad::RightY.code == GLFW_GAMEPAD_AXIS_RIGHT_Y);
static_assert(Input::Gamepad::LeftTrigger.code == GLFW_GAMEPAD_AXIS_LEFT_TRIGGER);
static_assert(Input::Gamepad::RightTrigger.code == GLFW_GAMEPAD_AXIS_RIGHT_TRIGGER);
static_assert(GLFW_JOYSTICK_1 == 0 && GLFW_JOYSTICK_LAST + 1 == Input::kJoystickCount);
static_assert(Input::PadState::kButtons == GLFW_GAMEPAD_BUTTON_LAST + 1);
static_assert(Input::PadState::kAxes == GLFW_GAMEPAD_AXIS_LAST + 1);


bool GivenToUi(const WindowEvent &event, bool listening, UiKeys &keys)
{
	if (event.kind == WindowEvent::Kind::Text)
		return !listening && !keys.textWithheld;
	if (event.kind != WindowEvent::Kind::Key)
		return true;
	const bool wasWithheld = keys.withheld.contains(event.code);
	if (!event.pressed)
	{
		keys.down.erase(event.code);
		keys.withheld.erase(event.code);
		if (keys.withheld.empty())
			keys.textWithheld = false;
		return !wasWithheld;
	}
	keys.down.insert(event.code);
	if (listening)
		keys.withheld.insert(event.code);
	keys.textWithheld = keys.withheld.contains(event.code);
	return !keys.textWithheld;
}


float GamepadAxisReading(int axis, float reading)
{
	const bool trigger =
	    axis == GLFW_GAMEPAD_AXIS_LEFT_TRIGGER || axis == GLFW_GAMEPAD_AXIS_RIGHT_TRIGGER;
	return trigger ? (reading + 1.0f) / 2.0f : reading;
}


std::vector<Input::JoystickDevice> WithoutGamepad(
    std::vector<Input::JoystickDevice> connected, std::optional<std::uint8_t> gamepad)
{
	const auto found = std::ranges::find_if(
	    connected, [&](const Input::JoystickDevice &device) { return device.slot == gamepad; });
	if (found != connected.end())
		std::erase_if(
		    connected,
		    [guid = found->guid](const Input::JoystickDevice &device) { return device.guid == guid; });
	return connected;
}


Rml::Input::KeyIdentifier RmlKey(int glfwKey)
{
	using namespace Rml::Input;
	if (glfwKey >= GLFW_KEY_A && glfwKey <= GLFW_KEY_Z)
		return static_cast<KeyIdentifier>(KI_A + (glfwKey - GLFW_KEY_A));
	if (glfwKey >= GLFW_KEY_0 && glfwKey <= GLFW_KEY_9)
		return static_cast<KeyIdentifier>(KI_0 + (glfwKey - GLFW_KEY_0));
	if (glfwKey >= GLFW_KEY_F1 && glfwKey <= GLFW_KEY_F12)
		return static_cast<KeyIdentifier>(KI_F1 + (glfwKey - GLFW_KEY_F1));
	switch (glfwKey)
	{
		case GLFW_KEY_SPACE: return KI_SPACE;
		case GLFW_KEY_ESCAPE: return KI_ESCAPE;
		case GLFW_KEY_ENTER: return KI_RETURN;
		case GLFW_KEY_TAB: return KI_TAB;
		case GLFW_KEY_BACKSPACE: return KI_BACK;
		case GLFW_KEY_INSERT: return KI_INSERT;
		case GLFW_KEY_DELETE: return KI_DELETE;
		case GLFW_KEY_RIGHT: return KI_RIGHT;
		case GLFW_KEY_LEFT: return KI_LEFT;
		case GLFW_KEY_DOWN: return KI_DOWN;
		case GLFW_KEY_UP: return KI_UP;
		case GLFW_KEY_PAGE_UP: return KI_PRIOR;
		case GLFW_KEY_PAGE_DOWN: return KI_NEXT;
		case GLFW_KEY_HOME: return KI_HOME;
		case GLFW_KEY_END: return KI_END;
		case GLFW_KEY_KP_ENTER: return KI_NUMPADENTER;
		case GLFW_KEY_LEFT_SHIFT: return KI_LSHIFT;
		case GLFW_KEY_LEFT_CONTROL: return KI_LCONTROL;
		case GLFW_KEY_LEFT_ALT: return KI_LMENU;
		case GLFW_KEY_RIGHT_SHIFT: return KI_RSHIFT;
		case GLFW_KEY_RIGHT_CONTROL: return KI_RCONTROL;
		case GLFW_KEY_RIGHT_ALT: return KI_RMENU;
		default: return KI_UNKNOWN;
	}
}


bool FeedRml(Ui::UiSystem &ui, const WindowEvent &event, const glm::dvec2 &scale)
{
	const int modifiers = RmlModifiers(event);
	bool over = false;
	if (event.kind == WindowEvent::Kind::MouseButton || event.kind == WindowEvent::Kind::Wheel)
	{
		const glm::dvec2 position = event.cursor * scale;
		ui.MouseMove(static_cast<int>(position.x), static_cast<int>(position.y), modifiers);
		over = ui.WantsMouse();
	}
	switch (event.kind)
	{
		case WindowEvent::Kind::MouseButton:
			ui.MouseButton(event.code, event.pressed, modifiers);
			break;
		case WindowEvent::Kind::Wheel:
			// RmlUi scrolls down for a positive delta, and GLFW's wheel is positive away from the user.
			ui.MouseWheel(static_cast<float>(-event.wheel.y), 0);
			break;
		case WindowEvent::Kind::Key:
			if (const Rml::Input::KeyIdentifier key = RmlKey(event.code); key != Rml::Input::KI_UNKNOWN)
				ui.Key(key, event.pressed, modifiers);
			break;
		case WindowEvent::Kind::Text: ui.Text(event.character); break;
	}
	return over;
}


void SceneMouse::Take(const WindowEvent &event, bool overWindow)
{
	if (event.kind == WindowEvent::Kind::Wheel && !overWindow)
		wheel += event.wheel;
	if (event.kind != WindowEvent::Kind::MouseButton)
		return;
	withheld.erase(event.code);
	if (!event.pressed)
		return;
	if (overWindow)
	{
		withheld.insert(event.code);
		return;
	}
	pressed.push_back(event.code);
	pressedAt = event.cursor;
}


void SceneMouse::Clear()
{
	pressed.clear();
	pressedAt.reset();
	wheel = glm::dvec2{0.0};
}


static_assert(Input::Keys::LeftShift.code == GLFW_KEY_LEFT_SHIFT);
static_assert(Input::Keys::LeftControl.code == GLFW_KEY_LEFT_CONTROL);


GlfwInput::~GlfwInput()
{
	if (g_pTarget == this)
		g_pTarget = nullptr;
}


void GlfwInput::Attach(GLFWwindow *window)
{
	Detach();
	m_pWindow = window;
	g_pTarget = this;
	g_previousScroll = glfwSetScrollCallback(window, &GlfwInput::OnScroll);
	g_previousKey = glfwSetKeyCallback(window, &GlfwInput::OnKey);
	g_previousButton = glfwSetMouseButtonCallback(window, &GlfwInput::OnMouseButton);
	g_previousChar = glfwSetCharCallback(window, &GlfwInput::OnChar);
	g_previousCursor = glfwSetCursorPosCallback(window, &GlfwInput::OnCursor);
	glfwGetCursorPos(window, &m_pointer.x, &m_pointer.y);
}


void GlfwInput::Detach()
{
	if (!m_pWindow)
		return;
	glfwSetScrollCallback(m_pWindow, g_previousScroll);
	glfwSetKeyCallback(m_pWindow, g_previousKey);
	glfwSetMouseButtonCallback(m_pWindow, g_previousButton);
	glfwSetCharCallback(m_pWindow, g_previousChar);
	glfwSetCursorPosCallback(m_pWindow, g_previousCursor);
	g_previousScroll = nullptr;
	g_previousKey = nullptr;
	g_previousButton = nullptr;
	g_previousChar = nullptr;
	g_previousCursor = nullptr;
	g_pTarget = nullptr;
	m_pWindow = nullptr;
}


void GlfwInput::Hold(GLFWwindow *window, bool held)
{
	if (held == m_held)
		return;
	m_held = held;
	glfwSetInputMode(window, GLFW_CURSOR, held ? GLFW_CURSOR_DISABLED : GLFW_CURSOR_NORMAL);
	if (glfwRawMouseMotionSupported() == GLFW_TRUE)
		glfwSetInputMode(window, GLFW_RAW_MOUSE_MOTION, held ? GLFW_TRUE : GLFW_FALSE);
	m_cursor.reset();
}


void GlfwInput::OnScroll(GLFWwindow *window, double x, double y)
{
	if (g_previousScroll)
		g_previousScroll(window, x, y);
	if (g_pTarget && g_pTarget->m_pWindow == window)
	{
		WindowEvent event;
		event.kind = WindowEvent::Kind::Wheel;
		event.wheel = {x, y};
		event.cursor = g_pTarget->m_pointer;
		g_pTarget->m_events.push_back(event);
	}
}


void GlfwInput::OnKey(GLFWwindow *window, int key, int scancode, int action, int mods)
{
	if (g_previousKey)
		g_previousKey(window, key, scancode, action, mods);
	if (g_pTarget && g_pTarget->m_pWindow == window)
	{
		g_pTarget->m_events.push_back(Pressed(WindowEvent::Kind::Key, key, action, mods));
		if (action == GLFW_PRESS)
			g_pTarget->m_wentDown.push_back({Input::Device::Keyboard, key});
	}
}


void GlfwInput::OnMouseButton(GLFWwindow *window, int button, int action, int mods)
{
	if (g_previousButton)
		g_previousButton(window, button, action, mods);
	if (g_pTarget && g_pTarget->m_pWindow == window)
	{
		WindowEvent event = Pressed(WindowEvent::Kind::MouseButton, button, action, mods);
		event.cursor = g_pTarget->m_pointer;
		g_pTarget->m_events.push_back(event);
	}
}


void GlfwInput::OnCursor(GLFWwindow *window, double x, double y)
{
	if (g_previousCursor)
		g_previousCursor(window, x, y);
	if (g_pTarget && g_pTarget->m_pWindow == window)
		g_pTarget->m_pointer = {x, y};
}


void GlfwInput::OnChar(GLFWwindow *window, unsigned int codepoint)
{
	if (g_previousChar)
		g_previousChar(window, codepoint);
	if (g_pTarget && g_pTarget->m_pWindow == window)
	{
		WindowEvent event;
		event.kind = WindowEvent::Kind::Text;
		event.character = static_cast<char32_t>(codepoint);
		g_pTarget->m_events.push_back(event);
	}
}


std::vector<Input::JoystickDevice> GlfwInput::ConnectedJoysticks() const
{
	std::vector<Input::JoystickDevice> connected;
	if (!m_controllers)
		return connected;
	for (std::uint8_t slot = 0; slot < Input::kJoystickCount; ++slot)
	{
		const int id = GLFW_JOYSTICK_1 + slot;
		if (glfwJoystickPresent(id) != GLFW_TRUE)
			continue;
		const char *guid = glfwGetJoystickGUID(id);
		connected.push_back({slot, guid ? guid : ""});
	}
	return WithoutGamepad(std::move(connected), GamepadSlot());
}


std::string GlfwInput::PadPath(std::uint8_t pad) const
{
	const char *path = m_controllers ? jettisonGlfwJoystickPath(GLFW_JOYSTICK_1 + pad) : nullptr;
	return path ? path : "";
}


void GlfwInput::Feed(
    GLFWwindow *window, Input::InputSystem &input, const SceneMouse &mouse, bool typing)
{
	const auto typed = [typing](Input::InputCode code)
	{
		const bool function = code.code >= GLFW_KEY_F1 && code.code <= GLFW_KEY_F25;
		return typing && code.device == Input::Device::Keyboard && !function &&
		       code != Input::Keys::Escape;
	};

	std::bitset<Input::kJoystickCount> present;
	for (std::uint8_t slot = 0; m_controllers && slot < Input::kJoystickCount; ++slot)
		present[slot] = glfwJoystickPresent(GLFW_JOYSTICK_1 + slot) == GLFW_TRUE;
	if (std::exchange(m_present, present) != present)
		input.DevicesChanged();

	// Each gamepad under its slot's number, which GLFW leaves it until it is disconnected, and the
	// first as the one gamepad of the bindings.
	std::optional<Input::PadState> gamepad;
	std::optional<std::uint8_t> gamepadSlot;
	for (std::uint8_t slot = 0; slot < Input::kPadCount; ++slot)
	{
		std::optional<Input::PadState> pad;
		if (GLFWgamepadstate state;
		    m_controllers && glfwGetGamepadState(GLFW_JOYSTICK_1 + slot, &state) == GLFW_TRUE)
		{
			pad.emplace();
			for (std::size_t button = 0; button < pad->buttons.size(); ++button)
				pad->buttons[button] = state.buttons[button] == GLFW_PRESS;
			for (std::size_t axis = 0; axis < pad->axes.size(); ++axis)
				pad->axes[axis] = GamepadAxisReading(static_cast<int>(axis), state.axes[axis]);
		}
		input.SetPad(slot, pad);
		if (pad && !gamepad)
		{
			gamepad = pad;
			gamepadSlot = slot;
		}
	}
	std::array<JoystickState, Input::kJoystickCount> joysticks{};

	// Which slot each binding's joystick number reads: the map's answer for the devices plugged in
	// now, or the slot of that number with no map.
	std::array<std::optional<std::uint8_t>, Input::kJoystickCount> slots{};
	if (m_pJoysticks)
		slots = m_pJoysticks->Assign(ConnectedJoysticks());
	else
		for (std::uint8_t number = 0; number < Input::kJoystickCount; ++number)
			if (m_controllers && number != gamepadSlot)
				slots[number] = number;
	const auto joystick = [&joysticks, &slots](std::uint8_t number) -> const JoystickState &
	{
		JoystickState &state = joysticks[number];
		if (!state.read)
		{
			state.read = true;
			if (!slots[number])
				return state;
			const int id = GLFW_JOYSTICK_1 + *slots[number];
			int axes = 0;
			int buttons = 0;

			// Null, with counts of zero, for a slot with nothing in it.
			const float *axis = glfwGetJoystickAxes(id, &axes);
			const unsigned char *button = glfwGetJoystickButtons(id, &buttons);
			if (axis)
				state.axes = {axis, static_cast<std::size_t>(axes)};
			if (button)
				state.buttons = {button, static_cast<std::size_t>(buttons)};
		}
		return state;
	};

	// What went down since the last feed first, so a press already released latches; the levels after
	// it say whether it is still held.
	std::vector<Input::InputCode> fed = input.BoundInputs();
	if (input.Listening())
	{
		const auto add =
		    [&fed](Input::Device device, int first, std::size_t count, std::uint8_t number = 0)
		{
			for (std::size_t index = 0; index < count; ++index)
				fed.push_back({device, first + static_cast<std::int32_t>(index), number});
		};
		add(Input::Device::Keyboard, GLFW_KEY_SPACE, GLFW_KEY_LAST - GLFW_KEY_SPACE + 1);
		if (gamepad)
		{
			add(Input::Device::GamepadButton, 0, gamepad->buttons.size());
			add(Input::Device::GamepadAxis, 0, gamepad->axes.size());
		}
		for (std::uint8_t number = 0; number < Input::kJoystickCount; ++number)
		{
			add(Input::Device::JoystickButton, 0, joystick(number).buttons.size(), number);
			add(Input::Device::JoystickAxis, 0, joystick(number).axes.size(), number);
		}
		std::ranges::sort(fed);
	}
	for (const Input::InputCode code : std::exchange(m_wentDown, {}))
		if (std::ranges::binary_search(fed, code) && !typed(code))
			input.SetButton(code, true);
	for (const int button : mouse.pressed)
		if (const Input::InputCode code{Input::Device::MouseButton, button};
		    std::ranges::binary_search(fed, code))
			input.SetButton(code, true);

	for (const Input::InputCode code : fed)
	{
		switch (code.device)
		{
			case Input::Device::Keyboard:
				// glfwGetKey reports an error for a code outside its range rather than answering.
				if (code.code >= GLFW_KEY_SPACE && code.code <= GLFW_KEY_LAST)
					input.SetButton(code, !typed(code) && glfwGetKey(window, code.code) == GLFW_PRESS);
				break;
			case Input::Device::MouseButton:
				if (code.code >= 0 && code.code <= GLFW_MOUSE_BUTTON_LAST)
					input.SetButton(
					    code, !mouse.withheld.contains(code.code) &&
					              glfwGetMouseButton(window, code.code) == GLFW_PRESS);
				break;
			case Input::Device::GamepadButton:
			case Input::Device::GamepadAxis:
			{
				// A gamepad unplugged reads as released and centred, not as frozen where it was. A
				// negative code is past the end of both.
				const auto index = static_cast<std::size_t>(code.code);
				if (code.device == Input::Device::GamepadButton && index < Input::PadState::kButtons)
					input.SetButton(code, gamepad && gamepad->buttons[index]);
				else if (code.device == Input::Device::GamepadAxis && index < Input::PadState::kAxes)
					input.SetAxis(code, gamepad ? gamepad->axes[index] : 0.0f);
				break;
			}
			case Input::Device::JoystickAxis:
			case Input::Device::JoystickButton:
			{
				if (code.joystick >= Input::kJoystickCount || code.code < 0)
					break;

				// One unplugged, or an axis or button it does not have, reads centred and released.
				const JoystickState &state = joystick(code.joystick);
				const auto index = static_cast<std::size_t>(code.code);
				if (code.device == Input::Device::JoystickAxis)
					input.SetAxis(code, index < state.axes.size() ? state.axes[index] : 0.0f);
				else
					input.SetButton(
					    code, index < state.buttons.size() && state.buttons[index] == GLFW_PRESS);
				break;
			}
			case Input::Device::MouseAxis: break;
		}
	}

	input.AddAxisDelta({Input::Device::MouseAxis, 2}, static_cast<float>(mouse.wheel.x));
	input.AddAxisDelta({Input::Device::MouseAxis, 3}, static_cast<float>(mouse.wheel.y));

	glm::dvec2 cursor{0.0};
	glfwGetCursorPos(window, &cursor.x, &cursor.y);
	if (m_cursor)
	{
		input.AddAxisDelta({Input::Device::MouseAxis, 0}, static_cast<float>(cursor.x - m_cursor->x));
		input.AddAxisDelta({Input::Device::MouseAxis, 1}, static_cast<float>(cursor.y - m_cursor->y));
	}
	m_cursor = cursor;
}
} // namespace Jettison::App
