#include <jettison/input/Actions.h>
#include <jettison/input/InputCode.h>
#include <jettison/input/ShellActions.h>

#include <jettison/core/Config.h>

#include <doctest/doctest.h>

#include <algorithm>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

using namespace Jettison::Input;

namespace
{
constexpr InputCode W = Keys::Character('w');
constexpr InputCode S = Keys::Character('s');
constexpr InputCode LeftY{Device::GamepadAxis, 1};
constexpr InputCode MouseX{Device::MouseAxis, 0};
constexpr InputCode MouseY{Device::MouseAxis, 1};

// Flight at the bottom, the map over it, the console over both.
struct Fixture
{
	InputSystem input;
	ActionId throttle = input.DefineAction("throttle", ActionType::Axis);
	ActionId fire = input.DefineAction("fire", ActionType::Button);
	ActionId pan = input.DefineAction("pan", ActionType::Vector);
	ActionId close = input.DefineAction("close", ActionType::Button);


	Fixture()
	{
		input.DefineContext("flight");
		input.DefineContext("map");
		input.DefineContext("console", true);
		input.Bind("flight", throttle, {W, S});
		input.Bind("flight", throttle, {.input = LeftY, .scale = -1.0f, .deadZone = 0.1f});
		input.Bind("flight", fire, {Keys::Space});
		input.Bind("flight", fire, {{Device::MouseButton, 0}});
		input.Bind("map", pan, {.input = W, .component = 1});
		input.Bind("map", pan, {.input = MouseX});
		input.Bind("map", pan, {.input = MouseY, .scale = -1.0f, .component = 1});
		input.Bind("console", close, {Keys::Escape});
		input.PushContext("flight");
	}
};
} // namespace


TEST_CASE("Input: inputs are named as GLFW names them, and read back")
{
	CHECK(FormatInput(Keys::Escape) == "Key.Escape");
	CHECK(FormatInput(W) == "Key.W");
	CHECK(FormatInput(Keys::Character('7')) == "Key.7");
	CHECK(FormatInput(Keys::F1) == "Key.F1");
	CHECK(FormatInput({Device::Keyboard, 314}) == "Key.F25");
	CHECK(FormatInput({Device::Keyboard, 325}) == "Key.Keypad5");
	CHECK(FormatInput({Device::MouseButton, 1}) == "Mouse.Right");
	CHECK(FormatInput(MouseY) == "MouseAxis.Y");
	CHECK(FormatInput({Device::GamepadButton, 14}) == "Gamepad.DpadLeft");
	CHECK(FormatInput(LeftY) == "GamepadAxis.LeftY");
	CHECK(FormatInput({Device::Keyboard, 161}) == "Key.#161");
	CHECK(FormatInput(Joysticks::Axis(0, 2)) == "Joystick1.Axis2");
	CHECK(FormatInput(Joysticks::Button(15, 23)) == "Joystick16.Button23");

	for (const InputCode input :
	     {Keys::Escape, W, Keys::Character('7'), Keys::F1, InputCode{Device::Keyboard, 325},
	      InputCode{Device::MouseButton, 1}, MouseY, LeftY, InputCode{Device::Keyboard, 161},
	      Joysticks::Axis(0, 2), Joysticks::Axis(3, 0), Joysticks::Button(15, 23)})
	{
		CAPTURE(FormatInput(input));
		CHECK(ParseInput(FormatInput(input)) == input);
	}
	for (const char *text :
	     {"", "W", "Key.", "Key.w", "Key.F26", "Key.#x", "Pad.A", "Mouse.Fourth", "Joystick0.Axis1",
	      "Joystick17.Axis1", "Joystick.Axis1", "Joystick1.Axis", "Joystick1.Axis-1", "Joystick1.Hat0",
	      "Joystick1.Button2x"})
	{
		CAPTURE(text);
		CHECK_FALSE(ParseInput(text));
	}
}


TEST_CASE("Input: bindings as text round-trip, and text that is not bindings is refused")
{
	const std::vector<Binding> bindings{
	    {W, S},
	    {.input = LeftY, .scale = -1.0f, .deadZone = 0.15f},
	    {.input = MouseY, .scale = 0.5f, .component = 1}};
	const std::string text = FormatBindings(bindings);
	CHECK(text == "Key.W/Key.S, GamepadAxis.LeftY*-1~0.15, y:MouseAxis.Y*0.5");
	CHECK(ParseBindings(text) == bindings);
	CHECK(ParseBindings("  ") == std::vector<Binding>{});
	CHECK(ParseBindings("x:Key.A") == std::vector<Binding>{{Keys::Character('A')}});
	CHECK_FALSE(ParseBindings("Key.W,"));
	CHECK_FALSE(ParseBindings("Key.W*fast"));
	CHECK_FALSE(ParseBindings("Key.W~-1"));
	CHECK_FALSE(ParseBindings("Key.W~1"));
	CHECK_FALSE(ParseBindings("Key.W/Nothing.X"));
}


TEST_CASE("Input: a button's edges come from one poll to the next, and a tap inside a frame counts")
{
	Fixture fixture;
	InputSystem &input = fixture.input;
	input.Poll();
	CHECK_FALSE(input.IsPressed(fixture.fire));

	input.SetButton(Keys::Space, true);
	input.Poll();
	CHECK(input.IsPressed(fixture.fire));
	CHECK(input.WasPressedThisFrame(fixture.fire));
	input.Poll();
	CHECK(input.IsPressed(fixture.fire));
	CHECK_FALSE(input.WasPressedThisFrame(fixture.fire));

	input.SetButton(Keys::Space, false);
	input.Poll();
	CHECK(input.WasReleasedThisFrame(fixture.fire));

	// Down and up before the poll: pressed for that frame, then released.
	input.SetButton({Device::MouseButton, 0}, true);
	input.SetButton({Device::MouseButton, 0}, false);
	input.Poll();
	CHECK(input.WasPressedThisFrame(fixture.fire));
	input.Poll();
	CHECK(input.WasReleasedThisFrame(fixture.fire));
}


TEST_CASE("Input: a button's bindings are each pressed or not, and never added up")
{
	const InputCode left{Device::GamepadAxis, 4};
	const InputCode right{Device::GamepadAxis, 5};
	InputSystem input;
	const ActionId fire = input.DefineAction("fire", ActionType::Button);
	input.DefineContext("flight");
	for (const InputCode code : {left, right, LeftY, Keys::Space})
		input.Bind("flight", fire, {code});
	input.PushContext("flight");
	const auto axis = [&](InputCode code, float reading)
	{
		input.SetAxis(code, reading);
		input.Poll();
		return input.IsPressed(fire);
	};

	// Two light pulls are no press, and two whole ones are one.
	CHECK_FALSE(axis(left, 0.3f));
	CHECK_FALSE(axis(right, 0.3f));
	CHECK(input.Axis(fire) == 0.0f);
	CHECK(axis(left, 1.0f));
	CHECK(axis(right, 1.0f));
	CHECK(input.Axis(fire) == 1.0f);
	(void)axis(left, 0.0f);
	(void)axis(right, 0.0f);

	// A stick pushed the way that is not bound neither presses nor cancels a key held.
	CHECK_FALSE(axis(LeftY, -1.0f));
	input.SetButton(Keys::Space, true);
	input.Poll();
	CHECK(input.IsPressed(fire));
}


TEST_CASE("Input: an axis sums its bindings, with a dead zone, and is clamped")
{
	Fixture fixture;
	InputSystem &input = fixture.input;
	input.SetButton(W, true);
	input.Poll();
	CHECK(input.Axis(fixture.throttle) == 1.0f);

	input.SetButton(S, true);
	input.Poll();
	CHECK(input.Axis(fixture.throttle) == 0.0f);

	input.SetButton(W, false);
	input.SetButton(S, false);
	input.SetAxis(LeftY, 0.05f);
	input.Poll();
	CHECK(input.Axis(fixture.throttle) == 0.0f);

	// Stick forward is negative on GLFW's Y; the binding's scale turns it round. Outside the dead
	// zone the reading starts again from 0, so the fine movement past its edge is kept.
	input.SetAxis(LeftY, -0.6f);
	input.Poll();
	CHECK(input.Axis(fixture.throttle) == doctest::Approx(0.5f / 0.9f));
	input.SetAxis(LeftY, -0.11f);
	input.Poll();
	CHECK(input.Axis(fixture.throttle) == doctest::Approx(0.01f / 0.9f));
	input.SetAxis(LeftY, -1.0f);
	input.Poll();
	CHECK(input.Axis(fixture.throttle) == doctest::Approx(1.0f));
	input.SetButton(W, true);
	input.Poll();
	CHECK(input.Axis(fixture.throttle) == 1.0f);

	// A mouse's motion is not a level, so a dead zone does not swallow it.
	input.Bind("flight", fixture.throttle, {.input = MouseX, .deadZone = 0.5f});
	input.SetButton(W, false);
	input.SetAxis(LeftY, 0.0f);
	input.AddAxisDelta(MouseX, 0.3f);
	input.Poll();
	CHECK(input.Axis(fixture.throttle) == doctest::Approx(0.3f));
	CHECK_THROWS_AS(
	    input.Bind("flight", fixture.throttle, {.input = LeftY, .deadZone = 1.0f}), std::logic_error);
}


TEST_CASE("Input: a joystick's axes and buttons drive actions, each joystick its own")
{
	// A HOTAS: the stick is one joystick and the throttle another, with an axis numbered as the
	// stick's is, and both bind to the same action.
	Fixture fixture;
	InputSystem &input = fixture.input;
	input.Bind("flight", fixture.throttle, {Joysticks::Axis(1, 2), {}, -1.0f, 0.05f});
	input.Bind("flight", fixture.fire, {Joysticks::Button(0, 0)});
	const std::vector<InputCode> bound = input.BoundInputs();
	CHECK(std::ranges::binary_search(bound, Joysticks::Axis(1, 2)));
	CHECK_FALSE(std::ranges::binary_search(bound, Joysticks::Axis(0, 2)));

	input.SetAxis(Joysticks::Axis(0, 2), -1.0f);
	input.Poll();
	CHECK(input.Axis(fixture.throttle) == 0.0f);
	input.SetAxis(Joysticks::Axis(1, 2), -0.75f);
	input.SetButton(Joysticks::Button(0, 0), true);
	input.Poll();
	CHECK(input.Axis(fixture.throttle) == doctest::Approx(0.7f / 0.95f));
	CHECK(input.WasPressedThisFrame(fixture.fire));
}


TEST_CASE("Input: a higher context claims its inputs, and an opaque one hides everything below")
{
	Fixture fixture;
	InputSystem &input = fixture.input;
	input.PushContext("map");
	input.SetButton(W, true);
	input.SetButton(Keys::Space, true);
	input.AddAxisDelta(MouseX, 12.0f);
	input.AddAxisDelta(MouseX, 3.0f);
	input.AddAxisDelta(MouseY, 4.0f);
	input.Poll();

	// W pans the map, so the flight context under it does not throttle; space is not the map's.
	CHECK(input.Axis(fixture.throttle) == 0.0f);
	CHECK(input.Vector(fixture.pan) == glm::vec2{15.0f, -3.0f});
	CHECK(input.IsPressed(fixture.fire));

	// Motion is per poll.
	input.Poll();
	CHECK(input.Vector(fixture.pan) == glm::vec2{0.0f, 1.0f});

	input.PushContext("console");
	input.SetButton(Keys::Escape, true);
	input.Poll();
	CHECK(input.IsPressed(fixture.close));
	CHECK_FALSE(input.IsPressed(fixture.fire));
	CHECK(input.Vector(fixture.pan) == glm::vec2{0.0f});
	CHECK(input.WasReleasedThisFrame(fixture.fire));

	input.PopContext();
	input.PopContext();
	input.Poll();
	CHECK(input.Axis(fixture.throttle) == 1.0f);
}


TEST_CASE("Input: a binding's negative input is claimed, and a claimed one silences the binding below")
{
	Fixture fixture;
	InputSystem &input = fixture.input;
	constexpr InputCode Q = Keys::Character('q');
	constexpr InputCode L = Keys::Character('l');

	// The map's pan claims space as its negative x, so flight's fire, below it, does not see it.
	input.Bind("map", fixture.pan, {L, Keys::Space});
	input.PushContext("map");
	input.SetButton(Keys::Space, true);
	input.Poll();
	CHECK(input.Vector(fixture.pan) == glm::vec2{-1.0f, 0.0f});
	CHECK_FALSE(input.IsPressed(fixture.fire));

	// Flight's Q/W pair has the map's W as its negative, so it reads nothing while the map is up.
	input.Bind("flight", fixture.throttle, {Q, W});
	input.SetButton(Keys::Space, false);
	input.SetButton(Q, true);
	input.Poll();
	CHECK(input.Axis(fixture.throttle) == 0.0f);
	input.PopContext();
	input.Poll();
	CHECK(input.Axis(fixture.throttle) == 1.0f);

	// An action the map binds only by an override is read there all the same.
	input.Rebind("map", fixture.fire, {{Keys::Enter}});
	input.PushContext("map");
	input.SetButton(Keys::Enter, true);
	input.Poll();
	CHECK(input.IsPressed(fixture.fire));
}


TEST_CASE("Input: a key held through a change of context is no press in the context it lands in")
{
	Fixture fixture;
	InputSystem &input = fixture.input;
	input.Bind("map", fixture.close, {Keys::Space});
	input.Poll();
	input.SetButton(Keys::Space, true);
	input.Poll();
	CHECK(input.WasPressedThisFrame(fixture.fire));

	// Space opened the map and is still down: the map's close is held, not pressed.
	input.PushContext("map");
	input.Poll();
	CHECK(input.IsPressed(fixture.close));
	CHECK_FALSE(input.WasPressedThisFrame(fixture.close));
	CHECK(input.WasReleasedThisFrame(fixture.fire));

	input.SetButton(Keys::Space, false);
	input.Poll();
	CHECK(input.WasReleasedThisFrame(fixture.close));
	input.SetButton(Keys::Space, true);
	input.Poll();
	CHECK(input.WasPressedThisFrame(fixture.close));
}


TEST_CASE("Input: rebinds override the defaults, and only they are saved and loaded")
{
	Fixture fixture;
	InputSystem &input = fixture.input;
	input.Rebind("flight", fixture.fire, {{Keys::Enter}});
	CHECK(input.Bindings("flight", fixture.fire) == std::vector<Binding>{{Keys::Enter}});
	input.SetButton(Keys::Space, true);
	input.Poll();
	CHECK_FALSE(input.IsPressed(fixture.fire));

	Jettison::Core::Config config;
	input.SaveBindings(config);
	CHECK(config.GetString("input.flight.fire") == "Key.Enter");
	CHECK_FALSE(config.GetString("input.flight.throttle"));

	Fixture other;
	other.input.LoadBindings(config);
	CHECK(other.input.Bindings("flight", other.fire) == std::vector<Binding>{{Keys::Enter}});
	other.input.ResetBindings("flight", other.fire);
	CHECK(other.input.Bindings("flight", other.fire).size() == 2);

	// Saved again, the reset is taken out of the settings, so it stays reset when they are loaded.
	other.input.SaveBindings(config);
	CHECK_FALSE(config.GetString("input.flight.fire"));

	Jettison::Core::Config bad;
	bad.Set("input.flight.fire", "Key.Enter");
	bad.Set("input.map.pan", "y:Key.Banana");
	CHECK_THROWS_WITH_AS(
	    other.input.LoadBindings(bad), "Input: input.map.pan is 'y:Key.Banana', which is not bindings",
	    std::runtime_error);

	// Nothing was applied, the good key included.
	CHECK(other.input.Bindings("flight", other.fire).size() == 2);
	bad.Set("input.map.pan", "Key.W");
	bad.Set("input.flight.throttle", "y:Key.W");
	CHECK_THROWS_WITH_AS(
	    other.input.LoadBindings(bad),
	    doctest::Contains("input.flight.throttle: Input: action 'throttle' has no component 1"),
	    std::runtime_error);
}


TEST_CASE("Input: new defaults replace the old, under the player's override, and are not saved")
{
	Fixture fixture;
	InputSystem &input = fixture.input;
	input.SetDefaults("flight", fixture.fire, {{Keys::Enter}});
	CHECK(input.Bindings("flight", fixture.fire) == std::vector<Binding>{{Keys::Enter}});
	Jettison::Core::Config config;
	input.SaveBindings(config);
	CHECK_FALSE(config.GetString("input.flight.fire"));

	// The player's choice stands through a change of the defaults, and is undone to the new ones.
	input.Rebind("flight", fixture.fire, {{Keys::F1}});
	input.SetDefaults("flight", fixture.fire, {{Keys::F5}});
	CHECK(input.Bindings("flight", fixture.fire) == std::vector<Binding>{{Keys::F1}});
	input.ResetBindings("flight", fixture.fire);
	CHECK(input.Bindings("flight", fixture.fire) == std::vector<Binding>{{Keys::F5}});

	// One bad binding refuses the lot.
	CHECK_THROWS_AS(
	    input.SetDefaults("flight", fixture.fire, {{Keys::F9}, {.input = W, .component = 1}}),
	    std::logic_error);
	CHECK(input.Bindings("flight", fixture.fire) == std::vector<Binding>{{Keys::F5}});
}


TEST_CASE("Input: listening hears the next button to go down, not one held, and nothing acts on it")
{
	Fixture fixture;
	InputSystem &input = fixture.input;

	// Held as listening begins, and fed for the first time only then.
	input.SetButton(Keys::Space, true);
	input.Poll();
	CHECK(input.IsPressed(fixture.fire));
	input.Listen();
	input.SetButton(Keys::Enter, true);
	input.Poll();
	CHECK_FALSE(input.IsPressed(fixture.fire));
	CHECK_FALSE(input.WasReleasedThisFrame(fixture.fire));
	input.Poll();
	CHECK(input.Listening());
	CHECK_FALSE(input.TakeHeard());

	// The mouse is not heard; the key let go of and pressed again is, and fires nothing while it is
	// held, though the action reads it held.
	input.SetButton({Device::MouseButton, 0}, true);
	input.SetButton(Keys::Space, false);
	input.Poll();
	CHECK(input.Listening());
	input.SetButton({Device::MouseButton, 0}, false);
	input.SetButton(Keys::Space, true);
	input.Poll();
	CHECK_FALSE(input.Listening());
	CHECK_FALSE(input.IsPressed(fixture.fire));
	CHECK(input.TakeHeard() == HeardInput{Keys::Space, 1});
	CHECK_FALSE(input.TakeHeard());
	for (int poll = 0; poll < 2; ++poll)
	{
		input.Poll();
		CHECK(input.IsPressed(fixture.fire));
		CHECK_FALSE(input.WasPressedThisFrame(fixture.fire));
	}

	// Released and pressed once more, it fires.
	input.SetButton(Keys::Space, false);
	input.Poll();
	input.SetButton(Keys::Space, true);
	input.Poll();
	CHECK(input.WasPressedThisFrame(fixture.fire));
}


TEST_CASE("Input: a tap shorter than a frame is heard, and stopping gives a key held no press")
{
	Fixture fixture;
	InputSystem &input = fixture.input;
	input.SetButton(Keys::Enter, false);
	input.Listen();
	input.Poll();
	input.SetButton(Keys::Enter, true);
	input.SetButton(Keys::Enter, false);
	input.Poll();
	CHECK(input.TakeHeard() == HeardInput{Keys::Enter, 1});

	input.SetButton(Keys::Space, true);
	input.Listen();
	input.Poll();
	input.StopListening();
	CHECK_FALSE(input.Listening());
	input.Poll();
	CHECK(input.IsPressed(fixture.fire));
	CHECK_FALSE(input.WasPressedThisFrame(fixture.fire));
}


TEST_CASE("Input: listening hears an axis moved past half its travel, and which way")
{
	Fixture fixture;
	InputSystem &input = fixture.input;
	const InputCode trigger{Device::GamepadAxis, 5};
	const InputCode lever = Joysticks::Axis(0, 2);
	const auto poll = [&input](InputCode axis, float reading)
	{
		input.SetAxis(axis, reading);
		input.Poll();
		return input.TakeHeard();
	};

	// A throttle lever resting at one end and a trigger held are not heard where they rest, nor a
	// stick leant on.
	input.SetAxis(lever, -1.0f);
	input.SetAxis(trigger, 1.0f);
	input.SetAxis(LeftY, 0.1f);
	input.Listen();
	input.Poll();
	input.Poll();
	CHECK_FALSE(poll(LeftY, -0.5f));
	CHECK(input.Axis(fixture.throttle) == 0.0f);
	CHECK(poll(LeftY, -0.9f) == HeardInput{LeftY, -1});

	// Let go of and pressed again, the trigger is.
	input.SetAxis(LeftY, 0.0f);
	input.Listen();
	input.Poll();
	CHECK_FALSE(poll(trigger, 0.0f));
	CHECK(poll(trigger, 0.8f) == HeardInput{trigger, 1});

	// The lever is heard once it is past its middle; the furthest moved of two is the one heard.
	input.Listen();
	input.Poll();
	CHECK_FALSE(poll(lever, 0.0f));
	input.SetAxis(LeftY, 0.7f);
	CHECK(poll(lever, 1.0f) == HeardInput{lever, 1});
}


TEST_CASE("Input: what an action is on is its inputs, each with the way it is moved for it")
{
	Fixture fixture;
	InputSystem &input = fixture.input;
	using Inputs = std::vector<HeardInput>;
	CHECK(input.InputsOf("flight", fixture.throttle) == Inputs{{W, 1}, {LeftY, -1}});
	CHECK(input.InputsOf("flight", fixture.throttle, -1) == Inputs{{S, 1}, {LeftY, 1}});
	CHECK(
	    input.InputsOf("flight", fixture.fire) ==
	    Inputs{{Keys::Space, 1}, {{Device::MouseButton, 0}, 1}});
	CHECK(input.InputsOf("map", fixture.pan, 1, 1) == Inputs{{W, 1}, {MouseY, -1}});
	CHECK(input.InputsOf("map", fixture.pan, -1, 1) == Inputs{{MouseY, 1}});

	input.Rebind("flight", fixture.fire, {});
	CHECK(input.InputsOf("flight", fixture.fire).empty());
	CHECK_THROWS_AS((void)input.InputsOf("map", fixture.fire), std::logic_error);
	CHECK_THROWS_AS((void)input.InputsOf("cockpit", fixture.fire), std::logic_error);
	CHECK_THROWS_AS((void)input.InputsOf("flight", fixture.throttle, 1, 1), std::logic_error);
}


TEST_CASE("Input: the device last used changes at a press or a deliberate movement, not at rest")
{
	Fixture fixture;
	InputSystem &input = fixture.input;
	const InputCode pad{Device::GamepadButton, 0};
	const InputCode mouse{Device::MouseButton, 0};
	const InputCode lever = Joysticks::Axis(0, 2);
	input.Bind("map", fixture.close, {pad});
	input.Bind("map", fixture.pan, {lever});
	const auto axis = [&input](InputCode code, float reading)
	{
		input.SetAxis(code, reading);
		input.Poll();
		return input.LastUsed();
	};
	const auto press = [&input](InputCode code)
	{
		for (const bool down : {false, true, false})
		{
			input.SetButton(code, down);
			input.Poll();
		}
		return input.LastUsed();
	};
	CHECK(input.LastUsed() == DeviceGroup::KeyboardMouse);

	// A stick that drifts and a throttle left forward are not used.
	input.SetAxis(lever, 1.0f);
	CHECK(axis(LeftY, 0.2f) == DeviceGroup::KeyboardMouse);
	CHECK(axis(LeftY, 0.5f) == DeviceGroup::KeyboardMouse);
	CHECK(axis(lever, 0.9f) == DeviceGroup::KeyboardMouse);
	const std::uint64_t before = input.Revision();
	CHECK(axis(LeftY, -0.9f) == DeviceGroup::Gamepad);
	CHECK(input.Revision() == before + 1);

	// The mouse moving is no use of it, its button is; the stick let go after it changes nothing.
	input.AddAxisDelta(MouseX, 40.0f);
	input.Poll();
	CHECK(input.LastUsed() == DeviceGroup::Gamepad);
	CHECK(press(mouse) == DeviceGroup::KeyboardMouse);
	CHECK(axis(LeftY, 0.0f) == DeviceGroup::KeyboardMouse);
	CHECK(press(pad) == DeviceGroup::Gamepad);
	CHECK(press(W) == DeviceGroup::KeyboardMouse);

	// The lever pulled through its centre and back is; unplugged and plugged in again, it is not.
	(void)axis(lever, 0.0f);
	CHECK(axis(lever, 1.0f) == DeviceGroup::Joystick);
	CHECK(press(W) == DeviceGroup::KeyboardMouse);
	input.DevicesChanged();
	CHECK(axis(lever, 0.0f) == DeviceGroup::KeyboardMouse);
	input.DevicesChanged();
	CHECK(axis(lever, -1.0f) == DeviceGroup::KeyboardMouse);

	const std::uint64_t still = input.Revision();
	input.Poll();
	CHECK(input.Revision() == still);
	input.Rebind("flight", fixture.fire, {{W}});
	CHECK(input.Revision() > still);
	const std::uint64_t rebound = input.Revision();
	input.ResetBindings("flight", fixture.fire);
	CHECK(input.Revision() > rebound);
	const std::uint64_t reset = input.Revision();
	input.SetDefaults("flight", fixture.fire, {{W}});
	CHECK(input.Revision() > reset);
	const std::uint64_t set = input.Revision();
	Jettison::Core::Config config;
	config.Set("input.flight.fire", std::string{"Key.F"});
	input.LoadBindings(config);
	CHECK(input.Revision() > set);
}


TEST_CASE("Input: a device taken up the poll after another is noticed, and one let go is not")
{
	Fixture fixture;
	InputSystem &input = fixture.input;
	input.SetAxis(LeftY, 0.0f);
	input.SetButton(Keys::Space, false);
	input.Poll();
	input.SetAxis(LeftY, 1.0f);
	input.Poll();
	CHECK(input.LastUsed() == DeviceGroup::Gamepad);
	input.SetButton(Keys::Space, true);
	input.Poll();
	CHECK(input.LastUsed() == DeviceGroup::KeyboardMouse);
	input.SetAxis(LeftY, 0.0f);
	input.Poll();
	CHECK(input.LastUsed() == DeviceGroup::KeyboardMouse);
}


TEST_CASE("Input: an input no action is on any more is neither fed nor a use of its device")
{
	Fixture fixture;
	InputSystem &input = fixture.input;
	const auto isBound = [&input](InputCode code)
	{ return std::ranges::binary_search(input.BoundInputs(), code); };
	const auto use = [&input](InputCode code)
	{
		for (const bool down : {false, true, false})
		{
			input.SetButton(code, down);
			input.Poll();
		}
		return input.LastUsed();
	};
	const auto usePad = [&input]
	{
		for (const float reading : {0.0f, 1.0f, 0.0f})
		{
			input.SetAxis(LeftY, reading);
			input.Poll();
		}
		return input.LastUsed();
	};

	input.Rebind("flight", fixture.fire, {{Keys::Enter}});
	CHECK_FALSE(isBound(Keys::Space));
	CHECK(isBound(Keys::Enter));
	REQUIRE(usePad() == DeviceGroup::Gamepad);
	CHECK(use(Keys::Space) == DeviceGroup::Gamepad);
	CHECK(use(Keys::Enter) == DeviceGroup::KeyboardMouse);

	input.Rebind("flight", fixture.fire, {});
	CHECK_FALSE(isBound(Keys::Enter));
	input.ResetBindings("flight", fixture.fire);
	CHECK(isBound(Keys::Space));
	REQUIRE(usePad() == DeviceGroup::Gamepad);
	CHECK(use(Keys::Space) == DeviceGroup::KeyboardMouse);
}


TEST_CASE("Input: setup mistakes are refused at the call")
{
	Fixture fixture;
	InputSystem &input = fixture.input;
	CHECK_THROWS_AS(input.DefineAction("throttle", ActionType::Axis), std::logic_error);
	CHECK_THROWS_AS(input.DefineAction("throttle.up", ActionType::Axis), std::logic_error);
	CHECK_THROWS_AS(input.DefineContext("flight"), std::logic_error);
	CHECK_THROWS_AS((void)input.Action("thrust"), std::logic_error);
	CHECK(input.Action("fire") == fixture.fire);
	CHECK_THROWS_AS(input.PushContext("cockpit"), std::logic_error);
	CHECK_THROWS_AS(
	    input.Bind("flight", fixture.throttle, {.input = W, .component = 1}), std::logic_error);
	CHECK_THROWS_AS(input.Bind("flight", ActionId{99}, {W}), std::logic_error);
	input.PopContext();
	CHECK_THROWS_AS(input.PopContext(), std::logic_error);

	const std::vector<InputCode> bound = input.BoundInputs();

	// W, S, the stick, space, the left button, the mouse's two axes and escape.
	CHECK(bound.size() == 8);
	CHECK(std::ranges::is_sorted(bound));
}


TEST_CASE("Input: each player's gamepad and the keyboard drive the same actions apart")
{
	InputSystem input;
	const ActionId drive = input.DefineAction("drive", ActionType::Axis);
	const ActionId fire = input.DefineAction("fire", ActionType::Button);
	const ActionId look = input.DefineAction("look", ActionType::Vector);
	input.DefineContext("arena");
	input.Bind("arena", drive, {W, S});
	input.Bind("arena", drive, {.input = LeftY, .scale = -1.0f, .deadZone = 0.1f});
	input.Bind("arena", fire, {Keys::Space});
	input.Bind("arena", fire, {Gamepad::A});
	input.Bind("arena", look, {MouseX});
	input.PushContext("arena");
	CHECK(input.ConnectedPads().empty());

	// Two in slots that are not the first two, as pads after a stick are; the first is fed as the one
	// gamepad too, as the shell does.
	const PlayerDevice first = Pad(1);
	const PlayerDevice second = Pad(3);
	PadState one;
	PadState two;
	const auto poll = [&]
	{
		input.SetPad(1, one);
		input.SetPad(3, two);
		input.SetAxis(LeftY, one.axes[1]);
		input.SetButton(Gamepad::A, one.buttons[0]);
		input.Poll();
	};
	poll();
	one.axes[1] = -1.0f;
	two.axes[1] = 0.55f;
	two.buttons[0] = true;
	input.SetButton(S, true);
	input.AddAxisDelta(MouseX, 7.0f);
	poll();
	CHECK(input.ConnectedPads() == std::vector<PlayerDevice>{first, second});
	CHECK(input.Axis(drive, first) == 1.0f);
	CHECK(input.Axis(drive, second) == doctest::Approx(-0.5));
	CHECK(input.Axis(drive, PlayerDevice::KeyboardMouse) == -1.0f);
	CHECK(input.Vector(look, PlayerDevice::KeyboardMouse).x == 7.0f);
	CHECK(input.Vector(look, first).x == 0.0f);

	// Which one a button was pressed on; and a read of no one's in particular is the first's and the
	// keyboard's, and never the second's.
	CHECK(input.WasPressedThisFrame(fire, second));
	CHECK_FALSE(input.IsPressed(fire, first));
	CHECK_FALSE(input.IsPressed(fire, PlayerDevice::KeyboardMouse));
	CHECK_FALSE(input.IsPressed(fire));
	CHECK(input.Axis(drive) == 0.0f);

	// The first held, then pulled out: released at once, and the second's press goes on as it was.
	one.buttons[0] = true;
	poll();
	CHECK(input.WasPressedThisFrame(fire, first));
	input.SetPad(1, std::nullopt);
	input.Poll();
	CHECK(input.WasReleasedThisFrame(fire, first));
	CHECK(input.Axis(drive, first) == 0.0f);
	CHECK(input.IsPressed(fire, second));
	CHECK_FALSE(input.WasPressedThisFrame(fire, second));
	CHECK(input.Axis(drive, second) == doctest::Approx(-0.5));
	CHECK(input.ConnectedPads() == std::vector<PlayerDevice>{second});

	// A number no gamepad has reads nothing, and one there cannot be is refused.
	CHECK_FALSE(input.IsPressed(fire, Pad(0)));
	CHECK_THROWS_AS(input.IsPressed(fire, Pad(kPadCount)), std::out_of_range);
	CHECK_THROWS_AS(input.SetPad(kPadCount, one), std::out_of_range);
}


TEST_CASE("Input: what is down as the input passes to another is let go, until it is pressed anew")
{
	Fixture fixture;
	InputSystem &input = fixture.input;
	PadState pad;
	pad.buttons[static_cast<std::size_t>(Gamepad::A.code)] = true;
	input.Bind("flight", fixture.fire, {Gamepad::A});
	const auto feed = [&](bool w, bool held)
	{
		input.SetButton(W, w);
		pad.buttons[static_cast<std::size_t>(Gamepad::A.code)] = held;
		input.SetPad(1, pad);
		input.Poll();
	};
	feed(true, true);
	CHECK(input.Axis(fixture.throttle) == 1.0f);
	CHECK(input.IsPressed(fixture.fire, Pad(1)));

	input.Withhold();
	feed(true, true);
	feed(true, true);
	CHECK(input.Axis(fixture.throttle) == 0.0f);
	CHECK_FALSE(input.IsPressed(fixture.fire, Pad(1)));

	feed(false, false);
	feed(true, true);
	CHECK(input.Axis(fixture.throttle) == 1.0f);
	CHECK(input.WasPressedThisFrame(fixture.fire, Pad(1)));
}


TEST_CASE("Input: a player's gamepad is under the contexts, the rebinding and the listening of all")
{
	Fixture fixture;
	InputSystem &input = fixture.input;
	input.Rebind("flight", fixture.fire, {{Gamepad::X}});
	input.Bind("map", fixture.close, {Gamepad::X});
	input.Poll();
	PadState pad;
	pad.buttons[2] = true;
	input.SetPad(1, pad);
	input.Poll();
	CHECK(input.WasPressedThisFrame(fixture.fire, Pad(1)));

	// Held as the map comes over it: the map's, and no press there.
	input.PushContext("map");
	input.Poll();
	CHECK_FALSE(input.IsPressed(fixture.fire, Pad(1)));
	CHECK(input.IsPressed(fixture.close, Pad(1)));
	CHECK_FALSE(input.WasPressedThisFrame(fixture.close, Pad(1)));

	// Nothing acts while the input system listens, which hears the one gamepad of the bindings alone.
	input.Listen();
	input.Poll();
	input.Poll();
	CHECK_FALSE(input.IsPressed(fixture.close, Pad(1)));
	CHECK_FALSE(input.TakeHeard());
	CHECK(input.LastUsed() == DeviceGroup::KeyboardMouse);
}


TEST_CASE("Input: the panels are arranged by the keys and by a gamepad, and the game hears neither")
{
	InputSystem shell;
	const ShellActions actions = DefineShellActions(shell);
	const ActionId drive = shell.DefineAction("drive", ActionType::Button);
	shell.DefineContext("game");
	shell.Bind("game", drive, {Keys::Right});
	shell.Bind("game", drive, {Gamepad::LeftX});
	shell.PushContext("shell");
	shell.PushContext("game");
	shell.PushContext("arranging");
	shell.Poll();

	shell.SetButton(Keys::Right, true);
	shell.SetButton(Keys::Up, true);
	shell.Poll();
	CHECK(shell.Vector(actions.arrangeMove) == glm::vec2{1.0f, -1.0f});
	shell.SetButton(Keys::Right, false);
	shell.SetButton(Keys::Up, false);

	// Down the screen for a stick pulled back, and sized while the trigger is held.
	shell.SetAxis(Gamepad::LeftX, -1.0f);
	shell.SetAxis(Gamepad::LeftY, 1.0f);
	shell.SetAxis(Gamepad::RightTrigger, 1.0f);
	shell.Poll();
	CHECK(shell.Vector(actions.arrangeMove) == glm::vec2{-1.0f, 1.0f});
	CHECK(shell.IsPressed(actions.arrangeSize));
	CHECK_FALSE(shell.IsPressed(drive));
}

namespace
{
constexpr InputCode M = Keys::Character('m');

// The fixture's game with two mods under it, as the shell has them.
struct ModFixture : Fixture
{
	ActionId toggle;
	ActionId colour;
	ActionId other;


	ModFixture()
	{
		input.PopContext();
		input.DefineContext(std::string{kModContext});
		toggle = input.DefineModAction("meter", "toggle");
		colour = input.DefineModAction("meter", "colour");
		other = input.DefineModAction("trade-ledger", "toggle");
		input.PushContext(kModContext);
		input.PushContext("flight");
	}


	bool Presses(ActionId action, InputCode key)
	{
		input.Poll();
		input.SetButton(key, true);
		input.Poll();
		const bool pressed = input.WasPressedThisFrame(action);
		input.SetButton(key, false);
		input.Poll();
		return pressed;
	}
};
} // namespace


TEST_CASE("Input: a mod's action is on nothing until the player binds it, and acts under the game's")
{
	ModFixture fixture;
	InputSystem &input = fixture.input;
	CHECK(input.Bindings(kModContext, fixture.toggle).empty());
	CHECK_FALSE(fixture.Presses(fixture.toggle, M));
	input.Rebind(kModContext, fixture.toggle, {{M}});
	CHECK(fixture.Presses(fixture.toggle, M));
	CHECK_FALSE(fixture.Presses(fixture.other, M));

	// Nothing of a mod's acts while an opaque context is up.
	input.PushContext("console");
	CHECK_FALSE(fixture.Presses(fixture.toggle, M));
	input.PopContext();

	// By the mod's name, which a <key> element and a screen of bindings use.
	CHECK(input.Action("trade_ledger.toggle") == fixture.other);
	std::vector<std::string> names;
	for (const NamedAction &action : input.ActionsOf(kModContext))
		names.push_back(action.name);
	CHECK(names == std::vector<std::string>{"meter.colour", "meter.toggle", "trade_ledger.toggle"});
	CHECK(input.InputsOf(kModContext, fixture.toggle) == std::vector<HeardInput>{{M, 1}});
	CHECK_THROWS_AS(input.DefineModAction("meter", "toggle"), std::logic_error);
	CHECK_THROWS_AS(input.DefineModAction("trade_ledger", "toggle"), std::logic_error);
	CHECK_THROWS_AS(input.DefineModAction("meter", "put away"), std::logic_error);
	CHECK_THROWS_AS(input.DefineModAction("", "toggle"), std::logic_error);
}


TEST_CASE("Input: a mod's action is refused an input the game or another mod has, saying which has it")
{
	ModFixture fixture;
	InputSystem &input = fixture.input;
	CHECK_THROWS_WITH_AS(
	    input.Rebind(kModContext, fixture.toggle, {{Keys::Space}}),
	    "Input: 'meter.toggle' is not put on Key.Space, which flight.fire has: a mod's action takes "
	    "none "
	    "that the game or another mod has",
	    std::invalid_argument);

	// The other key of a pair is the game's as well, and so is one of a context that is not up.
	CHECK(input.HolderOf(fixture.toggle, S) == "flight.throttle");
	CHECK(input.HolderOf(fixture.toggle, MouseX) == "map.pan");
	CHECK_THROWS_AS(input.Rebind(kModContext, fixture.toggle, {{M}, {S}}), std::invalid_argument);
	CHECK(input.Bindings(kModContext, fixture.toggle).empty());
	input.Rebind(kModContext, fixture.toggle, {{M}});
	CHECK_THROWS_AS(input.Rebind(kModContext, fixture.other, {{M}}), std::invalid_argument);
	CHECK(input.HolderOf(fixture.other, M) == "mods.meter.toggle");

	// A mod may put two of its own on one, and one an opaque context has, where no mod's is read.
	input.Rebind(kModContext, fixture.colour, {{M}});
	CHECK(fixture.Presses(fixture.toggle, M));
	CHECK(fixture.Presses(fixture.colour, M));
	input.Rebind(kModContext, fixture.other, {{Keys::Escape}});
	CHECK(fixture.Presses(fixture.other, Keys::Escape));

	// Nor does one come by the game's keys through the game's contexts, or the game's action by the
	// mods'.
	CHECK_THROWS_AS(input.Rebind("flight", fixture.toggle, {{M}}), std::logic_error);
	CHECK_THROWS_AS(input.Bind("flight", fixture.toggle, {M}), std::logic_error);
	CHECK_THROWS_AS(input.SetDefaults("flight", fixture.toggle, {{M}}), std::logic_error);
	CHECK_THROWS_AS(input.Rebind(kModContext, fixture.fire, {{M}}), std::logic_error);
}


TEST_CASE(
    "Input: a mod's action gives up a key the game comes to have, keeps its binding, and has it back")
{
	ModFixture fixture;
	InputSystem &input = fixture.input;
	input.Rebind(kModContext, fixture.toggle, {{M}});

	// In a context that is not up too: the key is the game's.
	for (const char *context : {"flight", "map"})
	{
		CAPTURE(context);
		const ActionId action = std::string{context} == "flight" ? fixture.fire : fixture.pan;
		input.Rebind(context, action, {{M}});
		CHECK_FALSE(fixture.Presses(fixture.toggle, M));
		CHECK(input.GivesUpTo(fixture.toggle, {M}).has_value());
		CHECK(input.Bindings(kModContext, fixture.toggle) == std::vector<Binding>{{M}});
		input.ResetBindings(context, action);
		CHECK(fixture.Presses(fixture.toggle, M));
	}
}


TEST_CASE("Input: two mods' actions kept on one key are the first's, and what a gone mod left is kept")
{
	Jettison::Core::Config config;
	config.Set("input.mods.meter.toggle", "Key.M");
	config.Set("input.mods.trade_ledger.toggle", "Key.M");
	config.Set("input.mods.gone.toggle", "Key.K");
	config.Set("input.flight.fire", "Key.F");
	ModFixture fixture;
	InputSystem &input = fixture.input;
	input.LoadBindings(config, kModContext);
	CHECK(input.Bindings("flight", fixture.fire).size() == 2);
	CHECK(fixture.Presses(fixture.toggle, M));
	CHECK_FALSE(fixture.Presses(fixture.other, M));
	CHECK(input.GivesUpTo(fixture.other, {M}) == "mods.meter.toggle");
	CHECK_FALSE(input.GivesUpTo(fixture.toggle, {M}));
	input.LoadBindings(config);
	input.SaveBindings(config);
	for (const auto &[key, text] :
	     {std::pair{"input.mods.meter.toggle", "Key.M"},
	      std::pair{"input.mods.trade_ledger.toggle", "Key.M"},
	      std::pair{"input.mods.gone.toggle", "Key.K"}, std::pair{"input.flight.fire", "Key.F"}})
		CHECK(config.GetString(key) == text);

	// An action of the game's that a file has among the mods' is the file's error, and so the other
	// way.
	for (const char *key : {"input.mods.fire", "input.flight.meter.toggle"})
	{
		CAPTURE(key);
		Jettison::Core::Config wrong;
		wrong.Set(key, "Key.M");
		CHECK_THROWS_AS(input.LoadBindings(wrong), std::runtime_error);
	}
}
