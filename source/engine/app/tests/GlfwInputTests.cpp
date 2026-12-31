#include "GlfwInput.h"

#include <GLFW/glfw3.h>
#include <RmlUi/Core/Context.h>
#include <doctest/doctest.h>

#include <cstdint>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include <jettison/test/Scratch.h>
#include <jettison/ui/DataModel.h>
#include <jettison/ui/UiSystem.h>
#include <jettison/vfs/FileSystem.h>

using namespace Jettison;
using namespace Rml::Input;


// GLFW's numbers are written out, so they are checked against GLFW's names by hand.
TEST_CASE(
    "GlfwInput: a key GLFW numbers is RmlUi's of the same name, and one RmlUi does not read is none")
{
	CHECK(App::RmlKey('A') == KI_A);
	CHECK(App::RmlKey('Z') == KI_Z);
	CHECK(App::RmlKey('7') == KI_7);
	CHECK(App::RmlKey(290) == KI_F1);
	CHECK(App::RmlKey(301) == KI_F12);
	CHECK(App::RmlKey(256) == KI_ESCAPE);
	CHECK(App::RmlKey(257) == KI_RETURN);
	CHECK(App::RmlKey(259) == KI_BACK);
	CHECK(App::RmlKey(335) == KI_NUMPADENTER);
	CHECK(App::RmlKey(346) == KI_RMENU);
	CHECK(App::RmlKey(302) == KI_UNKNOWN);
	CHECK(App::RmlKey(348) == KI_UNKNOWN);
}


TEST_CASE("GlfwInput: a click is the element's the cursor was over then, not where it went after")
{
	const Test::Scratch scratch{"glfw-input-tests"};
	scratch.Put(
	    "ui/pair.rml",
	    "<rml><head><style>button { display: block; position: absolute; top: 0px; width: 100px;"
	    " height: 50px; } #a { left: 0px; } #b { left: 200px; }</style></head>"
	    "<body data-model=\"pair\"><button id=\"a\" data-event-click=\"press('a')\"/>"
	    "<button id=\"b\" data-event-click=\"press('b')\"/></body></rml>");
	Vfs::FileSystem files;
	files.AddMount({"scratch", scratch.Directory(), false});
	Ui::UiSystem ui{files, 640, 480};
	std::vector<std::string> pressed;
	ui.CreateDataModel("pair").BindEvent(
	    "press", [&pressed](const Rml::VariantList &arguments)
	    { pressed.push_back(arguments[0].Get<std::string>()); });
	ui.Show(ui.LoadDocument("ui/pair.rml"));
	ui.Update(0.0);
	Rml::Context &context = ui.Context();
	const auto button = [](bool down, glm::dvec2 cursor)
	{
		App::WindowEvent event;
		event.kind = App::WindowEvent::Kind::MouseButton;
		event.pressed = down;
		event.cursor = cursor;
		return event;
	};
	const glm::dvec2 unscaled{1.0};

	// Pressed and released over A, then moved to B before the frame read them: A's.
	for (const App::WindowEvent &event : {button(true, {50, 25}), button(false, {50, 25})})
		App::FeedRml(ui, event, unscaled);
	context.ProcessMouseMove(250, 25, 0);
	ui.Update(0.1);
	CHECK(pressed == std::vector<std::string>{"a"});

	// Pressed over A and released over B: neither's.
	for (const App::WindowEvent &event : {button(true, {50, 25}), button(false, {250, 25})})
		App::FeedRml(ui, event, unscaled);
	ui.Update(0.2);
	CHECK(pressed == std::vector<std::string>{"a"});

	// A window half the frame's size: the cursor is scaled to the frame's pixels.
	for (const App::WindowEvent &event : {button(true, {125, 12}), button(false, {125, 12})})
		App::FeedRml(ui, event, glm::dvec2{2.0});
	ui.Update(0.3);
	CHECK(pressed == std::vector<std::string>{"a", "b"});
}


TEST_CASE(
    "GlfwInput: a press, and the wheel, is the panel's or the scene's it was over, to its release")
{
	const Test::Scratch scratch{"glfw-input-tests"};
	scratch.Put(
	    "ui/panel.rml",
	    "<rml><head><style>button { display: block; position: absolute; top: 0px; left: 0px;"
	    " width: 100px; height: 50px; }</style></head>"
	    "<body data-model=\"panel\"><button data-event-click=\"close()\"/></body></rml>");
	Vfs::FileSystem files;
	files.AddMount({"scratch", scratch.Directory(), false});
	Ui::UiSystem ui{files, 640, 480};
	Ui::DocumentHandle panel;
	ui.CreateDataModel("panel").BindEvent(
	    "close", [&](const Rml::VariantList & /*arguments*/) { ui.Hide(panel); });
	panel = ui.LoadDocument("ui/panel.rml");
	ui.Show(panel);
	ui.Update(0.0);
	const glm::dvec2 onPanel{50.0, 25.0};
	const glm::dvec2 onScene{300.0, 200.0};
	App::SceneMouse mouse;
	const auto take = [&](App::WindowEvent::Kind kind, bool down, const glm::dvec2 &cursor)
	{
		App::WindowEvent event;
		event.kind = kind;
		event.pressed = down;
		event.cursor = cursor;
		event.wheel = {0.0, 1.0};
		mouse.Take(event, App::FeedRml(ui, event, glm::dvec2{1.0}));
	};
	using enum App::WindowEvent::Kind;

	// On the scene, then across the panel: the scene's all the way.
	take(MouseButton, true, onScene);
	CHECK(mouse.pressed == std::vector<int>{0});
	CHECK(mouse.pressedAt == onScene);
	CHECK(mouse.withheld.empty());
	mouse.Clear();
	take(MouseButton, false, onPanel);
	CHECK(mouse.withheld.empty());

	// The wheel over the panel scrolls it, though the cursor leaves it in the same frame.
	take(Wheel, false, onPanel);
	CHECK(mouse.wheel == glm::dvec2{0.0});
	take(Wheel, false, onScene);
	CHECK(mouse.wheel == glm::dvec2{0.0, 1.0});
	mouse.Clear();

	// On the panel, held off it: the panel's until it is released.
	take(MouseButton, true, onPanel);
	CHECK(mouse.withheld == std::set<int>{0});
	ui.Context().ProcessMouseMove(300, 200, 0);
	CHECK_FALSE(ui.WantsMouse());
	mouse.Clear();
	CHECK(mouse.withheld == std::set<int>{0});
	take(MouseButton, false, onScene);
	CHECK(mouse.withheld.empty());
	CHECK(ui.IsShown(panel));

	// A click that closes the panel is no press on the scene behind it.
	take(MouseButton, true, onPanel);
	take(MouseButton, false, onPanel);
	CHECK_FALSE(ui.IsShown(panel));
	CHECK(mouse.pressed.empty());
	CHECK_FALSE(mouse.pressedAt);
	take(MouseButton, true, onPanel);
	CHECK(mouse.pressed == std::vector<int>{0});
}


TEST_CASE("GlfwInput: the game UI is not given the keys pressed while the input system listens")
{
	const auto key = [](int code, bool pressed)
	{
		App::WindowEvent event;
		event.code = code;
		event.pressed = pressed;
		return event;
	};
	App::WindowEvent text;
	text.kind = App::WindowEvent::Kind::Text;
	App::WindowEvent click;
	click.kind = App::WindowEvent::Kind::MouseButton;
	App::UiKeys withheld;

	// The Enter that began listening was the UI's, and so is its release; its repeats are not.
	CHECK(App::GivenToUi(key(GLFW_KEY_ENTER, true), false, withheld));
	CHECK(App::GivenToUi(click, true, withheld));
	CHECK(App::GivenToUi(key(GLFW_KEY_ENTER, false), true, withheld));

	// The Space heard, with its text, its repeats once listening has ended and its release.
	CHECK_FALSE(App::GivenToUi(key(GLFW_KEY_SPACE, true), true, withheld));
	CHECK_FALSE(App::GivenToUi(text, true, withheld));
	CHECK_FALSE(App::GivenToUi(key(GLFW_KEY_SPACE, true), false, withheld));
	CHECK_FALSE(App::GivenToUi(text, false, withheld));
	CHECK(App::GivenToUi(key(GLFW_KEY_TAB, true), false, withheld));
	CHECK_FALSE(App::GivenToUi(key(GLFW_KEY_SPACE, false), false, withheld));
	CHECK(App::GivenToUi(key(GLFW_KEY_SPACE, true), false, withheld));
	CHECK(App::GivenToUi(text, false, withheld));

	// W held as the keyboard passes to a field: neither it nor its repeats are typed there, and another
	// key is, at once, though W is still down.
	CHECK(App::GivenToUi(key(GLFW_KEY_W, true), false, withheld));
	withheld.Withhold();
	CHECK_FALSE(App::GivenToUi(text, false, withheld));
	CHECK_FALSE(App::GivenToUi(key(GLFW_KEY_W, true), false, withheld));
	CHECK_FALSE(App::GivenToUi(text, false, withheld));
	CHECK(App::GivenToUi(key(GLFW_KEY_F, true), false, withheld));
	CHECK(App::GivenToUi(text, false, withheld));
	CHECK_FALSE(App::GivenToUi(key(GLFW_KEY_W, true), false, withheld));
	CHECK_FALSE(App::GivenToUi(text, false, withheld));
	CHECK_FALSE(App::GivenToUi(key(GLFW_KEY_W, false), false, withheld));
	CHECK(App::GivenToUi(key(GLFW_KEY_W, true), false, withheld));
	CHECK(App::GivenToUi(text, false, withheld));
}


TEST_CASE("GlfwInput: a trigger reads 0 released to 1 pressed home, and a stick as GLFW has it")
{
	for (const int trigger : {GLFW_GAMEPAD_AXIS_LEFT_TRIGGER, GLFW_GAMEPAD_AXIS_RIGHT_TRIGGER})
	{
		CHECK(App::GamepadAxisReading(trigger, -1.0f) == 0.0f);
		CHECK(App::GamepadAxisReading(trigger, 0.0f) == 0.5f);
		CHECK(App::GamepadAxisReading(trigger, 1.0f) == 1.0f);
	}
	CHECK(App::GamepadAxisReading(GLFW_GAMEPAD_AXIS_LEFT_Y, -1.0f) == -1.0f);
}


TEST_CASE("GlfwInput: the gamepad, with the joysticks its other sensors are, is no joystick as well")
{
	const std::vector<Input::JoystickDevice> connected{{0, "pad"}, {1, "pad"}, {2, "stick"}};
	const auto left = App::WithoutGamepad(connected, std::uint8_t{0});
	REQUIRE(left.size() == 1);
	CHECK(left[0].slot == 2);
	CHECK(App::WithoutGamepad(connected, std::nullopt).size() == 3);
}


TEST_CASE("GlfwInput: a key or button pressed and released between two feeds is pressed for one poll")
{
	// GLFW's null platform: a window with no display, whose events the test sends itself through the
	// callbacks the feed installed.
	glfwInitHint(GLFW_PLATFORM, GLFW_PLATFORM_NULL);
	REQUIRE(glfwInit() == GLFW_TRUE);
	glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
	glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
	GLFWwindow *window = glfwCreateWindow(64, 64, "taps", nullptr, nullptr);
	REQUIRE(window != nullptr);
	{
		App::GlfwInput feed;
		feed.Attach(window);
		const GLFWkeyfun onKey = glfwSetKeyCallback(window, nullptr);
		glfwSetKeyCallback(window, onKey);
		const GLFWmousebuttonfun onButton = glfwSetMouseButtonCallback(window, nullptr);
		glfwSetMouseButtonCallback(window, onButton);

		Input::InputSystem input;
		const Input::ActionId fire = input.DefineAction("fire", Input::ActionType::Button);
		const Input::ActionId pick = input.DefineAction("pick", Input::ActionType::Button);
		input.DefineContext("flight");
		input.Bind("flight", fire, {Input::Keys::Space});
		input.Bind("flight", pick, {{Input::Device::MouseButton, 0}});
		input.PushContext("flight");
		input.Poll();

		onKey(window, GLFW_KEY_SPACE, 0, GLFW_PRESS, 0);
		onKey(window, GLFW_KEY_SPACE, 0, GLFW_RELEASE, 0);
		onButton(window, GLFW_MOUSE_BUTTON_LEFT, GLFW_PRESS, 0);
		onButton(window, GLFW_MOUSE_BUTTON_LEFT, GLFW_RELEASE, 0);
		App::SceneMouse mouse;
		for (const App::WindowEvent &event : feed.TakeEvents())
			mouse.Take(event, false);
		feed.Feed(window, input, mouse);
		mouse.Clear();
		input.Poll();
		CHECK(input.WasPressedThisFrame(fire));
		CHECK(input.WasPressedThisFrame(pick));

		feed.Feed(window, input, mouse);
		input.Poll();
		CHECK(input.WasReleasedThisFrame(fire));
		CHECK(input.WasReleasedThisFrame(pick));

		// While a text field has the keyboard a letter is typed and no press, a function key still one.
		const auto typedKey = [&](int key)
		{
			feed.Feed(window, input, mouse, true);
			input.Poll();
			onKey(window, key, 0, GLFW_PRESS, 0);
			onKey(window, key, 0, GLFW_RELEASE, 0);
			feed.Feed(window, input, mouse, true);
			input.Poll();
			return input.WasPressedThisFrame(fire);
		};
		CHECK_FALSE(typedKey(GLFW_KEY_SPACE));
		for (const auto &[key, code] :
		     {std::pair{GLFW_KEY_F5, Input::Keys::F5}, std::pair{GLFW_KEY_ESCAPE, Input::Keys::Escape}})
		{
			input.Rebind("flight", fire, {{code}});
			CHECK(typedKey(key));
		}

		// A key nothing binds is fed only while the input system listens.
		const auto tap = [&]
		{
			feed.Feed(window, input, mouse);
			input.Poll();
			onKey(window, GLFW_KEY_J, 0, GLFW_PRESS, 0);
			onKey(window, GLFW_KEY_J, 0, GLFW_RELEASE, 0);
			feed.Feed(window, input, mouse);
			input.Poll();
			return input.TakeHeard();
		};
		CHECK_FALSE(tap());

		// A gamepad gone since the last feed, of which GLFW's null platform has none, is let go of.
		input.SetPad(2, Input::PadState{});
		feed.Feed(window, input, mouse);
		CHECK(input.ConnectedPads().empty());
		input.Listen();
		CHECK(tap() == Input::HeardInput{Input::Keys::Character('j'), 1});
		feed.Detach();
	}
	glfwDestroyWindow(window);
	glfwTerminate();
}
