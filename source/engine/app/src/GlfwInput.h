#pragma once

#include <bitset>
#include <cstdint>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include <RmlUi/Core/Input.h>
#include <glm/vec2.hpp>

#include <jettison/input/Actions.h>
#include <jettison/input/Joysticks.h>

struct GLFWwindow;

namespace Jettison::Ui
{
class UiSystem;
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

	// The wheel's steps, as GLFW gives them.
	glm::dvec2 wheel{0.0};

	// Where the cursor was when a button or the wheel moved, in window pixels from the top left: a
	// click is the element's it was over then, not wherever the cursor is when the frame reads it.
	glm::dvec2 cursor{0.0};
};

// GLFW's key to RmlUi's, for the keys a document's text fields and navigation read; KI_UNKNOWN for any
// other.
Rml::Input::KeyIdentifier RmlKey(int glfwKey);

// A key, button, character or wheel event to the game UI's documents, a character only while an
// element that takes text has focus (Ui::UiSystem::WantsKeyboard), as RmlUi takes text into nothing
// else. A button or the wheel moves RmlUi's cursor first to where it was then, by the scale from
// window to frame pixels. Whether a button or the wheel was over one of their elements there
// (Ui::UiSystem::WantsMouse), asked before the event, whose handler may hide it.
bool FeedRml(Ui::UiSystem &ui, const WindowEvent &event, const glm::dvec2 &scale);

// What of the mouse is the scene's, and so the actions', and not a window's over it, the dev tools' or
// the game UI's: each press and each step of the wheel is settled where the cursor was then, and a
// button stays with whichever had its press until it is released, whatever the press closed or the
// cursor has since crossed.
struct SceneMouse
{
	// A button or wheel event, in order, and whether it was over a window. Any other is passed over.
	void Take(const WindowEvent &event, bool overWindow);

	// What is of the last feed alone, before the next's events.
	void Clear();

	// The buttons pressed over a window and not released since.
	std::set<int> withheld;

	// The buttons that went down on the scene since the last feed, where the last of them did, in
	// window pixels from the top left, and the wheel's steps over it.
	std::vector<int> pressed;
	std::optional<glm::dvec2> pressedAt;
	glm::dvec2 wheel{0.0};
};

// The keys as the game UI is given them: what is down, and what of it is withheld until it is let go.
struct UiKeys
{
	// As the keyboard passes from one document to another, or between them and the game: what is down
	// does nothing in the one it comes to, not its repeats nor their text, until it is pressed anew.
	void Withhold()
	{
		withheld = down;
		textWithheld = !down.empty();
	}

	std::set<int> down;
	std::set<int> withheld;

	// The key pressed or repeated last is withheld, and so is the text that follows it.
	bool textWithheld{false};
};

// Whether the event is the game UI's. A key pressed while the input system listens is not, nor are its
// repeats and its release after, so the key heard does not also press the button that has the focus.
bool GivenToUi(const WindowEvent &event, bool listening, UiKeys &keys);

// A gamepad axis's reading as the input system takes it: GLFW's, but a trigger 0 released to 1 pressed
// home, where GLFW has -1 to 1.
float GamepadAxisReading(int axis, float reading);

// The devices joystick numbers are for, of those connected: all but the one read as the gamepad, and
// whatever shares its GUID, as a DualSense's motion sensors and touchpad do, joysticks of their own.
std::vector<Input::JoystickDevice> WithoutGamepad(
    std::vector<Input::JoystickDevice> connected, std::optional<std::uint8_t> gamepad);

// Feeds an InputSystem from GLFW by polling, once per frame, every input a context binds: keys,
// mouse buttons, the first gamepad connected, and each by its number (Input::Pad), every joystick's
// axes and buttons (each binding's joystick the device a JoystickMap says it is), and the cursor's
// motion. Polling rather than callbacks for the actions, which want a level; a key or button that went
// down since the last feed, as the callbacks heard, is fed as pressed before its level, so the input
// system's latch keeps a tap shorter than a frame for one poll. While the input system listens, every
// key, gamepad and joystick input is fed, bound or not. The wheel has no state to poll, and the UI
// wants each key, button and character in order, so those are callbacks, installed over the ImGui
// backend's, which they hand every event on to.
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

	// The event device a gamepad is read through, by its number (Input::Pad), "/dev/input/event<N>",
	// for its motors; empty for none connected.
	std::string PadPath(std::uint8_t pad) const;

	// The mouse's buttons and wheel are fed as far as they are the scene's: one a window has reads as
	// released. typing is a text field's on the keyboard: every key but Escape and the function keys is
	// fed as released, so an action a player puts on a letter does not act as the letter is typed.
	void Feed(
	    GLFWwindow *window, Input::InputSystem &input, const SceneMouse &mouse, bool typing = false);

	std::vector<WindowEvent> TakeEvents()
	{
		return std::exchange(m_events, {});
	}

	// Hides the cursor and holds it in the window, whose motion is then all that is fed of it, as the
	// hand made it where the system can say; or lets it go. The first feed after either has no motion.
	void Hold(GLFWwindow *window, bool held);

	bool Held() const
	{
		return m_held;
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

	bool m_held{false};

	// Where GLFW's events last put the cursor, as each button and wheel event is queued.
	glm::dvec2 m_pointer{0.0};

	// The keys that went down since the last feed.
	std::vector<Input::InputCode> m_wentDown;
	std::vector<WindowEvent> m_events;
};
} // namespace Jettison::App
