#pragma once

#include <bitset>
#include <cstdint>
#include <optional>
#include <set>
#include <utility>
#include <vector>

#include <RmlUi/Core/Input.h>
#include <glm/vec2.hpp>

#include <jettison/input/Actions.h>
#include <jettison/input/Joysticks.h>

struct GLFWwindow;

namespace Rml
{
class Context;
}

namespace Jettison::App
{
// What the window received as events since the last take, in order, for the UI: keys and buttons as
// they went down and up, text typed, and the wheel, which polling would miss or merge.
struct WindowEvent
{
	enum class Kind : std::uint8_t
	{
		Key,
		MouseButton,
		Text,
		Wheel,
	};
	Kind kind{Kind::Key};

	// GLFW's key or button number, and whether it went down.
	int code{0};
	bool pressed{false};
	bool shift{false};
	bool control{false};
	bool alt{false};
	char32_t character{0};
	float wheel{0.0f};

	// Where the cursor was when a button or the wheel moved, in window pixels from the top left: a
	// click is the element's it was over then, not wherever the cursor is when the frame reads it.
	glm::dvec2 cursor{0.0};
};

// GLFW's key to RmlUi's, for the keys a document's text fields and navigation read; KI_UNKNOWN for any
// other.
Rml::Input::KeyIdentifier RmlKey(int glfwKey);

// A key, button, character or wheel event to RmlUi's context the game UI's documents are in
// (Ui::UiSystem::Context), a character only while an element that takes text has focus
// (Ui::UiSystem::WantsKeyboard), as RmlUi takes text into nothing else. A button or the wheel moves
// RmlUi's cursor first to where it was then, by the scale from window to frame pixels.
void FeedRml(
    Rml::Context &context, const WindowEvent &event, bool textFocused, const glm::dvec2 &scale);

// Whether the game UI is given the event, as the input system listens or not (Input::InputSystem::
// Listen): not a key that goes down while it does, nor that key again until it is released, which
// withheld keeps between calls, so the key heard does not also press the button that has the focus.
bool GivenToUi(const WindowEvent &event, bool listening, std::set<int> &withheld);

// A gamepad axis's reading as the input system takes it: GLFW's, but a trigger 0 released to 1 pressed
// home, where GLFW has -1 to 1.
float GamepadAxisReading(int axis, float reading);

// The devices joystick numbers are for, of those connected: all but the one read as the gamepad, and
// whatever shares its GUID, as a DualSense's motion sensors and touchpad do, joysticks of their own.
std::vector<Input::JoystickDevice> WithoutGamepad(
    std::vector<Input::JoystickDevice> connected, std::optional<std::uint8_t> gamepad);

// Feeds an InputSystem from GLFW by polling, once per frame, every input a context binds: keys,
// mouse buttons, the first gamepad connected, every joystick's axes and buttons (each binding's
// joystick the device a JoystickMap says it is), and the cursor's motion. Polling rather than callbacks
// for the actions, which want a level; a key or button that went down since the last feed, as the
// callbacks heard, is fed as pressed before its level, so the input system's latch keeps a tap shorter
// than a frame for one poll. While the input system listens, every key, gamepad and joystick input is
// fed, bound or not. The wheel has no state to poll, and the UI wants each key, button and
// character in order, so those are callbacks, installed over the ImGui backend's, which they hand every
// event on to.
//
// One window at a time: GLFW's callbacks are free functions, and the window's user pointer is the
// renderer's.
class GlfwInput
{
  public:
	GlfwInput() = default;

	GlfwInput(const GlfwInput &) = delete;

	GlfwInput &operator=(const GlfwInput &) = delete;

	~GlfwInput();

	// After the ImGui backend has installed its callbacks, so the wheel's, the keys', the buttons' and
	// the text's come first and pass on to it. Detach puts the backend's back, before the window goes.
	void Attach(GLFWwindow *window);

	void Detach();

	// Which device each binding's joystick number reads (Input::JoystickMap), from the next feed; with
	// none, a number is GLFW's slot of that number. The map outlives the feeds.
	void SetJoysticks(const Input::JoystickMap *joysticks)
	{
		m_pJoysticks = joysticks;
	}

	// With false, every gamepad and joystick reads as not plugged in: a test's run, which is the same
	// whatever the machine has.
	void SetControllers(bool used)
	{
		m_controllers = used;
	}

	// The joysticks plugged in now, by slot, with their GUIDs, the gamepad not among them
	// (WithoutGamepad).
	std::vector<Input::JoystickDevice> ConnectedJoysticks() const;

	// mouseCaptured is the UI's claim on the mouse (ImGui's WantCaptureMouse): the wheel scrolls a
	// window under the cursor, not the camera behind it. typing is a text field's on the keyboard:
	// every key but Escape and the function keys is fed as released, so an action a player puts on a
	// letter does not act as the letter is typed.
	void Feed(
	    GLFWwindow *window, Input::InputSystem &input, bool mouseCaptured = false, bool typing = false);

	std::vector<WindowEvent> TakeEvents()
	{
		return std::exchange(m_events, {});
	}

	// Where the cursor was at the last feed, in window pixels from the top left; none before the
	// first.
	std::optional<glm::dvec2> Cursor() const
	{
		return m_cursor;
	}

  private:
	static void OnScroll(GLFWwindow *window, double x, double y);

	static void OnKey(GLFWwindow *window, int key, int scancode, int action, int mods);

	static void OnMouseButton(GLFWwindow *window, int button, int action, int mods);

	static void OnChar(GLFWwindow *window, unsigned int codepoint);

	static void OnCursor(GLFWwindow *window, double x, double y);

	GLFWwindow *m_pWindow{nullptr};
	const Input::JoystickMap *m_pJoysticks{nullptr};
	bool m_controllers{true};

	// GLFW's joystick slots with a device in them at the last feed, the gamepad's included.
	std::bitset<Input::kJoystickCount> m_present;

	// Where the cursor was at the last feed; none before the first, so it starts with no motion.
	std::optional<glm::dvec2> m_cursor;

	// The wheel's steps since the last feed.
	glm::dvec2 m_wheel{0.0};

	// Where GLFW's events last put the cursor, as each button and wheel event is queued.
	glm::dvec2 m_pointer{0.0};

	// The keys and mouse buttons that went down since the last feed.
	std::vector<Input::InputCode> m_wentDown;
	std::vector<WindowEvent> m_events;
};
} // namespace Jettison::App
