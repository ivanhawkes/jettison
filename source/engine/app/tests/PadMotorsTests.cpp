#include "GlfwInput.h"
#include "PadMotors.h"

#include <doctest/doctest.h>

#include <GLFW/glfw3.h>
#include <fcntl.h>
#include <linux/uinput.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <csignal>
#include <filesystem>
#include <format>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include <jettison/core/Descriptor.h>
#include <jettison/test/Checks.h>
#include <jettison/test/LogCapture.h>
#include <jettison/test/Scratch.h>

using namespace Jettison;
using namespace std::chrono_literals;
using App::MotorLevels;
using App::PadLevels;
using App::PadMotors;

namespace
{
// What happened, in order, told on one thread and waited for on another.
class Told
{
  public:
	void Add(std::string line)
	{
		const std::scoped_lock lock{m_mutex};
		m_lines.push_back(std::move(line));
	}


	std::vector<std::string> Lines() const
	{
		const std::scoped_lock lock{m_mutex};
		return m_lines;
	}


	// Whether a line that begins so is told within five seconds, from the one after skipped.
	bool Hears(std::string_view start, std::size_t skipped = 0) const
	{
		for (const auto until = PadMotors::Clock::now() + 5s; PadMotors::Clock::now() < until;
		     std::this_thread::sleep_for(1ms))
		{
			const std::vector<std::string> lines = Lines();
			if (lines.size() > skipped &&
			    std::any_of(
			        lines.begin() + static_cast<std::ptrdiff_t>(skipped), lines.end(),
			        [&](const std::string &line) { return line.starts_with(start); }))
				return true;
		}
		return false;
	}

  private:
	mutable std::mutex m_mutex;
	std::vector<std::string> m_lines;
};


PadLevels On(std::uint8_t pad, MotorLevels levels)
{
	PadLevels all{};
	all[pad] = levels;
	return all;
}


// A gamepad of this process's own (uinput), which tells what its motors are asked for. Of buttons alone
// unless it is to have a stick, so that GLFW, in this program or in a game someone is playing, passes
// it over.
class MadePad
{
  public:
	explicit MadePad(bool stick = false) : m_file{open("/dev/uinput", O_RDWR | O_NONBLOCK | O_CLOEXEC)}
	{
		REQUIRE_MESSAGE(m_file.Get() >= 0, "/dev/uinput: " << Core::ErrnoText());
		const auto set = [this](unsigned long request, int bit)
		{ REQUIRE(ioctl(m_file.Get(), request, bit) == 0); };
		set(UI_SET_EVBIT, EV_KEY);
		for (const int button : {BTN_SOUTH, BTN_EAST, BTN_NORTH, BTN_WEST, BTN_TL, BTN_TR, BTN_START})
			set(UI_SET_KEYBIT, button);
		set(UI_SET_EVBIT, EV_FF);
		set(UI_SET_FFBIT, FF_RUMBLE);
		if (stick)
			for (const int axis : {ABS_X, ABS_Y})
			{
				set(UI_SET_EVBIT, EV_ABS);
				uinput_abs_setup setup{};
				setup.code = static_cast<std::uint16_t>(axis);
				setup.absinfo.minimum = -100;
				setup.absinfo.maximum = 100;
				REQUIRE(ioctl(m_file.Get(), UI_ABS_SETUP, &setup) == 0);
			}
		uinput_setup setup{};
		setup.id = {BUS_VIRTUAL, 0x4a54, 0x0149, 1};
		std::string_view{"Jettison test pad"}.copy(setup.name, sizeof(setup.name) - 1);
		setup.ff_effects_max = 4;
		REQUIRE(ioctl(m_file.Get(), UI_DEV_SETUP, &setup) == 0);
		REQUIRE(ioctl(m_file.Get(), UI_DEV_CREATE) == 0);

		std::array<char, 64> name{};
		REQUIRE(ioctl(m_file.Get(), UI_GET_SYSNAME(64), name.data()) >= 0);
		for (const auto &entry : std::filesystem::directory_iterator{
		         std::filesystem::path{"/sys/devices/virtual/input"} / name.data()})
			if (entry.path().filename().string().starts_with("event"))
				m_path = "/dev/input/" + entry.path().filename().string();
		m_thread = std::jthread{[this](const std::stop_token &stop) { Answer(stop); }};

		// udev gives the player the device once it knows it for a gamepad.
		for (int tries = 0; tries < 500 && access(m_path.c_str(), R_OK | W_OK) != 0; ++tries)
			std::this_thread::sleep_for(10ms);
		REQUIRE_MESSAGE(access(m_path.c_str(), R_OK | W_OK) == 0, m_path << ": " << Core::ErrnoText());
	}


	const std::string &Path() const
	{
		return m_path;
	}


	void Press(int button, bool down) const
	{
		std::array<input_event, 2> events{};
		events[0].type = EV_KEY;
		events[0].code = static_cast<std::uint16_t>(button);
		events[0].value = down ? 1 : 0;
		REQUIRE(write(m_file.Get(), events.data(), sizeof(events)) == sizeof(events));
	}

	// How long it takes to answer an upload, as a program that makes a pad may.
	std::atomic<int> answersAfterMs{0};
	Told told;

  private:
	void Answer(const std::stop_token &stop)
	{
		while (!stop.stop_requested())
		{
			pollfd waited{m_file.Get(), POLLIN, 0};
			input_event event{};
			if (poll(&waited, 1, 20) <= 0 || read(m_file.Get(), &event, sizeof(event)) != sizeof(event))
				continue;
			const auto request = static_cast<std::uint32_t>(event.value);
			if (event.type == EV_UINPUT && event.code == UI_FF_UPLOAD)
			{
				uinput_ff_upload upload{};
				upload.request_id = request;
				ioctl(m_file.Get(), UI_BEGIN_FF_UPLOAD, &upload);
				std::this_thread::sleep_for(std::chrono::milliseconds{answersAfterMs});
				const ff_effect &effect = upload.effect;
				told.Add(
				    std::format(
				        "upload {} low {} high {} for {} ms", effect.id,
				        effect.u.rumble.strong_magnitude, effect.u.rumble.weak_magnitude,
				        effect.replay.length));
				ioctl(m_file.Get(), UI_END_FF_UPLOAD, &upload);
			}
			else if (event.type == EV_UINPUT && event.code == UI_FF_ERASE)
			{
				uinput_ff_erase erase{};
				erase.request_id = request;
				ioctl(m_file.Get(), UI_BEGIN_FF_ERASE, &erase);
				told.Add(std::format("erase {}", erase.effect_id));
				ioctl(m_file.Get(), UI_END_FF_ERASE, &erase);
			}
			else if (event.type == EV_FF)
				told.Add(event.value != 0 ? "play" : "stop");
		}
	}

	Core::UniqueDescriptor m_file;
	std::string m_path;
	std::jthread m_thread;
};
} // namespace


TEST_CASE("Pad motors: levels go to their gamepad as they change, are kept up, and end in a stop")
{
	Told told;
	PadMotors motors{[&](std::uint8_t pad, const std::string &path, const MotorLevels &levels)
	                 { told.Add(std::format("{} {} {} {}", pad, path, levels.low, levels.high)); }};
	std::array<std::string, 2> paths{"one", "two"};
	const auto pathOf = [&](std::uint8_t pad) { return pad < paths.size() ? paths[pad] : ""; };
	auto now = PadMotors::Clock::time_point{} + 1h;
	std::size_t asked = 0;

	// Each frame waits for what the last sent, so that what is sent is all that is counted.
	const auto drive = [&](const PadLevels &levels, std::chrono::milliseconds passed, bool sends)
	{
		now += passed;
		motors.Drive(levels, pathOf, now);
		asked += sends ? 1 : 0;
		if (sends)
			CHECK(told.Hears("", asked - 1));
		std::this_thread::sleep_for(2ms);
		CHECK(told.Lines().size() == asked);
	};
	drive({}, 16ms, false);
	drive(On(1, {0.5f, 0.25f}), 16ms, true);
	CHECK(told.Lines().back() == "1 two 0.5 0.25");
	drive(On(1, {0.5f, 0.25f}), 100ms, false);
	drive(On(1, {0.5f, 0.25f}), 100ms, true);
	drive(On(1, {0.4f, 0.25f}), 5ms, false);
	drive(On(1, {0.4f, 0.25f}), 10ms, true);
	CHECK(told.Lines().back() == "1 two 0.4 0.25");
	drive({}, 16ms, true);
	CHECK(told.Lines().back() == "1 two 0 0");
	drive({}, 1000ms, false);

	// Pulled out in the middle of one, and put back.
	drive(On(0, {1.0f, 0.0f}), 16ms, true);
	paths[0].clear();
	drive(On(0, {1.0f, 0.0f}), 300ms, false);
	drive({}, 16ms, false);
	paths[0] = "three";
	drive(On(0, {1.0f, 0.0f}), 16ms, true);
	CHECK(told.Lines().back() == "0 three 1 0");
}


TEST_CASE("Pad motors: a device that does not answer holds up no frame, and is then given the newest")
{
	Told told;
	std::atomic<bool> held{true};
	PadMotors motors{[&](std::uint8_t /*pad*/, const std::string & /*path*/, const MotorLevels &levels)
	                 {
		                 told.Add(std::format("{}", levels.low));
		                 while (held)
			                 std::this_thread::sleep_for(1ms);
	                 }};
	const auto pathOf = [](std::uint8_t) { return std::string{"pad"}; };
	auto now = PadMotors::Clock::time_point{} + 1h;
	const auto drive = [&](float low) { motors.Drive(On(0, {low, 0.0f}), pathOf, now += 20ms); };
	drive(1.0f);
	CHECK(told.Hears("1"));
	for (const float low : {0.75f, 0.5f, 0.0f})
		drive(low);
	held = false;
	while (told.Lines().size() < 2)
	{
		drive(0.0f);
		std::this_thread::sleep_for(1ms);
	}
	CHECK(told.Lines() == std::vector<std::string>{"1", "0"});
}


TEST_CASE("Pad motors: what is no gamepad, or is not there, is said once, and the run goes on")
{
	const Test::Scratch scratch{"pad-motors-tests"};
	const std::string plain = scratch.Put("event0", "").string();
	const Test::LogCapture log{"pads"};
	{
		PadMotors motors;
		auto now = PadMotors::Clock::time_point{} + 1h;
		for (const std::string &path : {plain, plain, scratch.Path("event1").string()})
			for (const float low : {1.0f, 0.5f, 0.0f})
			{
				motors.Drive(On(0, {low, 0.0f}), [&](std::uint8_t) { return path; }, now += 20ms);
				std::this_thread::sleep_for(20ms);
			}
	}
	const std::vector<std::string> said = log.Messages();
	REQUIRE(said.size() == 2);
	CHECK(Test::Contains(said[0], "event0 cannot be shaken: "));
	CHECK(Test::Contains(said[1], "event1 cannot be shaken: "));
}


// The kernel's part, on a gamepad this process makes: skipped, since it needs /dev/uinput, which few
// machines let a player write, and puts a device on the machine for a second. Asked for by
// jettison_app_tests -ns -tc='Pad device*' (docs/ui.md, "Rumble").
TEST_CASE("Pad device: its motors are asked for, and stopped as the shell goes" * doctest::skip())
{
	MadePad pad;
	{
		PadMotors motors;
		const auto pathOf = [&](std::uint8_t) { return pad.Path(); };
		motors.Drive(On(0, {1.0f, 0.5f}), pathOf);
		REQUIRE(pad.told.Hears("play"));
		CHECK(
		    pad.told.Lines() ==
		    std::vector<std::string>{"upload 0 low 65535 high 32768 for 500 ms", "play"});
		std::this_thread::sleep_for(20ms);
		motors.Drive({}, pathOf);
		CHECK(pad.told.Hears("stop"));
		std::this_thread::sleep_for(20ms);
		motors.Drive(On(0, {0.0f, 1.0f}), pathOf);
		REQUIRE(pad.told.Hears("play", 3));
		CHECK(pad.told.Lines()[3] == "upload 0 low 0 high 65535 for 500 ms");
	}
	CHECK(pad.told.Hears("stop", 5));
	CHECK(pad.told.Hears("erase 0", 5));
}


TEST_CASE("Pad device: a game that crashes or is killed leaves its motors still" * doctest::skip())
{
	for (const int signal : {SIGKILL, SIGSEGV, SIGABRT})
	{
		INFO(signal);
		MadePad pad;
		const pid_t game = fork();
		REQUIRE(game >= 0);
		if (game == 0)
		{
			std::signal(signal, SIG_DFL);
			PadMotors motors;
			while (true)
			{
				motors.Drive(On(0, {1.0f, 1.0f}), [&](std::uint8_t) { return pad.Path(); });
				std::this_thread::sleep_for(5ms);
			}
		}
		CHECK(pad.told.Hears("play"));

		// Shaking on, kept up past the time an effect is asked for.
		std::this_thread::sleep_for(2 * PadMotors::kHeld);
		const std::vector<std::string> shaking = pad.told.Lines();
		CHECK_FALSE(Test::Contains(shaking, "stop"));
		const std::size_t before = shaking.size();
		const auto killed = PadMotors::Clock::now();
		kill(game, signal);
		CHECK(pad.told.Hears("stop", before));
		MESSAGE(
		    "stopped ",
		    std::chrono::duration<double, std::milli>{PadMotors::Clock::now() - killed}.count(),
		    " ms after signal ", signal);
		CHECK(pad.told.Hears("erase", before));
		int status = 0;
		waitpid(game, &status, 0);
		CHECK(WTERMSIG(status) == signal);
	}
}


TEST_CASE("Pad device: one slow to answer, and one pulled out, hold up no frame" * doctest::skip())
{
	std::optional<MadePad> pad{std::in_place};
	const std::string path = pad->Path();
	const Test::LogCapture log{"pads"};
	PadMotors motors;
	std::chrono::duration<double, std::milli> longest{0.0};
	const auto drive = [&](float low)
	{
		const auto start = PadMotors::Clock::now();
		motors.Drive(On(0, {low, 0.0f}), [&](std::uint8_t) { return path; });
		longest = std::max<std::chrono::duration<double, std::milli>>(
		    longest, PadMotors::Clock::now() - start);
		std::this_thread::sleep_for(16ms);
	};
	pad->answersAfterMs = 200;
	for (int frame = 0; frame < 60; ++frame)
		drive(frame % 2 == 0 ? 1.0f : 0.5f);
	const std::size_t uploads = pad->told.Lines().size() / 2;
	MESSAGE(
	    uploads, " uploads of 200 ms in 60 frames, the longest frame's part ", longest.count(), " ms");
	CHECK(uploads < 10);
	CHECK(longest < 20ms);
	pad->answersAfterMs = 0;
	std::this_thread::sleep_for(250ms);
	pad.reset();
	for (int frame = 0; frame < 20; ++frame)
		drive(frame % 2 == 0 ? 1.0f : 0.5f);
	CHECK(log.Messages().size() == 1);
}


TEST_CASE(
    "Pad device: two of one model are told apart, and one put in another's place" * doctest::skip())
{
	std::optional<MadePad> first{std::in_place, true};
	const MadePad second{true};
	REQUIRE_MESSAGE(glfwInit() == GLFW_TRUE, "GLFW needs a display, as Xvfb's");
	App::GlfwInput input;
	const auto slotOf = [&](const MadePad &pad)
	{
		// GLFW looks for joysticks from the first question about one, as the feed's is.
		(void)glfwJoystickPresent(GLFW_JOYSTICK_1);
		glfwPollEvents();
		for (std::uint8_t slot = 0; slot < Input::kPadCount; ++slot)
			if (input.PadPath(slot) == pad.Path())
				return static_cast<int>(slot);
		return -1;
	};

	// The slot whose path is a pad's is the one that reads its button, and no other does.
	const auto reads = [&](const MadePad &pad)
	{
		pad.Press(BTN_SOUTH, true);
		std::vector<int> pressed;
		for (int slot = GLFW_JOYSTICK_1; slot <= GLFW_JOYSTICK_LAST; ++slot)
		{
			int count = 0;
			const unsigned char *buttons = glfwGetJoystickButtons(slot, &count);
			if (count > 0 && buttons[0] == GLFW_PRESS)
				pressed.push_back(slot);
		}
		pad.Press(BTN_SOUTH, false);
		return pressed;
	};
	const int one = slotOf(*first);
	const int two = slotOf(second);
	REQUIRE(one >= 0);
	REQUIRE(two >= 0);
	CHECK(one != two);
	CHECK(std::string{glfwGetJoystickGUID(one)} == glfwGetJoystickGUID(two));
	CHECK(reads(*first) == std::vector{one});
	CHECK(reads(second) == std::vector{two});

	first.reset();
	glfwPollEvents();
	CHECK_FALSE(glfwJoystickPresent(one));
	CHECK(input.PadPath(static_cast<std::uint8_t>(one)).empty());
	const MadePad third{true};
	CHECK(slotOf(third) == one);
	CHECK(slotOf(second) == two);
	CHECK(reads(third) == std::vector{one});
	glfwTerminate();
}
