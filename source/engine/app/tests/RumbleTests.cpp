#include <jettison/app/Rumble.h>

#include <doctest/doctest.h>

#include <format>
#include <string>
#include <string_view>
#include <vector>

#include <jettison/cues/CueQueue.h>
#include <jettison/sim/DefinitionRegistry.h>
#include <jettison/test/Checks.h>
#include <jettison/test/Scratch.h>
#include <jettison/vfs/FileSystem.h>

using namespace Jettison;
using App::MotorLevels;

namespace
{
constexpr std::string_view kLanding =
    "version: 1\ncue: craft.landed\nlow: 0.8\nhigh: 0.4\nseconds: 0.5\n"
    "fadeSeconds: 1\n";
constexpr std::string_view kKnock = "version: 1\ncue: craft.knock\nlow: 0.6\nseconds: 1\n"
                                    "swell: {by: speed, least: 0.5, full: 10}\n";


App::Rumble Load(const Test::Scratch &scratch)
{
	App::RegisterShakeTypes();
	Vfs::FileSystem files;
	files.AddMount({"base", scratch.Directory()});
	Sim::DefinitionRegistry definitions{files};
	definitions.Load<App::Shake>(App::kShakeDirectory, {App::kShakeVersion});
	return App::Rumble{definitions};
}


Cues::Cue Knock(double speed)
{
	Cues::Cue cue{.name = "craft.knock"};
	cue.Add("speed", speed);
	return cue;
}
} // namespace


TEST_CASE(
    "Rumble: a shake holds and then fades, on the gamepad it was for and at the player's strength")
{
	const Test::Scratch scratch{"rumble-tests"};
	scratch.Put("defs/shakes/landing.yaml", kLanding);
	App::Rumble rumble = Load(scratch);
	CHECK(rumble.CueNames() == std::vector<std::string>{"craft.landed"});
	CHECK(rumble.Update(0.25, 1.0f) == App::PadLevels{});

	rumble.Answer("craft.landed", {.name = "craft.landed"}, 1);
	App::PadLevels levels = rumble.Update(0.25, 1.0f);
	CHECK(levels[1] == MotorLevels{0.8f, 0.4f});
	CHECK(levels[0] == MotorLevels{});
	CHECK(rumble.Update(0.75, 0.5f)[1] == MotorLevels{0.4f, 0.2f});
	levels = rumble.Update(0.25, 1.0f);
	CHECK(levels[1].low == doctest::Approx(0.4));
	CHECK(levels[1].high == doctest::Approx(0.2));
	CHECK(rumble.Update(0.25, 0.0f)[1] == MotorLevels{});
	CHECK(rumble.Update(0.25, 1.0f)[1] == MotorLevels{});

	// One that a frame is longer than is felt for that frame.
	rumble.Answer("craft.landed", {.name = "craft.landed"}, 0);
	CHECK(rumble.Update(5.0, 1.0f)[0].low == 0.8f);
	CHECK(rumble.Update(0.25, 1.0f)[0] == MotorLevels{});
}


TEST_CASE("Rumble: shakes add up to a motor's most, follow a cue's value, and stop together")
{
	const Test::Scratch scratch{"rumble-tests"};
	scratch.Put("defs/shakes/landing.yaml", kLanding);
	scratch.Put("defs/shakes/knock.yaml", kKnock);
	App::Rumble rumble = Load(scratch);
	CHECK(rumble.CueNames() == std::vector<std::string>{"craft.knock", "craft.landed"});
	const auto knock = [&](double speed)
	{
		rumble.Answer("craft.knock", Knock(speed), 0);
		const float low = rumble.Update(0.0, 1.0f)[0].low;
		rumble.Stop();
		return low;
	};
	CHECK(knock(0.0) == doctest::Approx(0.3));
	CHECK(knock(5.0) == doctest::Approx(0.45));
	CHECK(knock(50.0) == doctest::Approx(0.6));
	CHECK(rumble.Update(0.0, 1.0f)[0] == MotorLevels{});

	rumble.Answer("craft.landed", {.name = "craft.landed"}, 0);
	rumble.Answer("craft.knock", Knock(10.0), 0);
	CHECK(rumble.Update(0.0, 1.0f)[0] == MotorLevels{1.0f, 0.4f});
	CHECK(rumble.Update(0.0, 0.5f)[0] == MotorLevels{0.5f, 0.2f});
}


TEST_CASE("Rumble: a shake that names no cue, turns no motor or lasts no time is refused by name")
{
	const Test::Scratch scratch{"rumble-tests"};
	for (const std::string_view bad :
	     {"cue: a..b\nlow: 1\nseconds: 1", "cue: a\nseconds: 1", "cue: a\nlow: 1.5\nseconds: 1",
	      "cue: a\nlow: -1\nhigh: 1\nseconds: 1", "cue: a\nlow: 1", "cue: a\nlow: 1\nseconds: 60",
	      "cue: a\nlow: .nan\nseconds: 1", "cue: a\nlow: 1\nseconds: 1\nswell: {by: x, full: 0}"})
	{
		INFO(bad);
		scratch.Put("defs/shakes/bad.yaml", std::format("version: 1\n{}\n", bad));
		CHECK(Test::Contains(Test::Refusal([&] { (void)Load(scratch); }), "defs/shakes/bad"));
	}
}


TEST_CASE("Rumble: whoever holds a gamepad feels it there, and a player on the keyboard nothing")
{
	Input::InputSystem input;
	const Input::ActionId fire = input.DefineAction("fire", Input::ActionType::Button);
	input.DefineContext("game");
	input.Bind("game", fire, {Input::Gamepad::A});
	input.Bind("game", fire, {Input::Keys::Space});
	input.PushContext("game");
	input.SetPad(2, Input::PadState{});
	input.SetPad(3, Input::PadState{});
	CHECK(App::PadOf(Input::Pad(3), input) == 3);
	CHECK_FALSE(App::PadOf(Input::PlayerDevice::KeyboardMouse, input));
	CHECK_FALSE(App::PadOf(std::nullopt, input));

	// The only player, by what they last used.
	const auto press = [&](Input::InputCode code)
	{
		input.SetButton(code, true);
		input.Poll();
		input.SetButton(code, false);
		input.Poll();
	};
	input.SetButton(Input::Gamepad::A, false);
	input.SetButton(Input::Keys::Space, false);
	input.Poll();
	CHECK_FALSE(App::PadOf(Input::PlayerDevice::All, input));
	press(Input::Gamepad::A);
	CHECK(App::PadOf(Input::PlayerDevice::All, input) == 2);
	press(Input::Keys::Space);
	CHECK_FALSE(App::PadOf(Input::PlayerDevice::All, input));
	press(Input::Gamepad::A);
	input.SetPad(2, std::nullopt);
	input.SetPad(3, std::nullopt);
	CHECK_FALSE(App::PadOf(Input::PlayerDevice::All, input));
}
